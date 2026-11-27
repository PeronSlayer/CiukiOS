# fx-t31-ddraw: Half-Life crash at hl.exe+00036900, installer Browse dialogs

Directive: `docs/directives/fx-t31.md`, item 2 (`ddraw`). Evidence: the hardware trial of
img31c (hardware image `3ad8ec67`, build `3ac987e39`). The private boot log was read in
place under `legacy/local/`; only derived figures are recorded here. The game binary was
read from the owner's local CD image for disassembly; no game bytes enter the tree.

## 1. Half-Life crash: not DirectDraw, a WM_PAINT sent to a hidden dialog

### Facts from the log

- `[win32] crash pid=27 tid=60 code=c0000005 module=hl.exe+00036900 eip=00436900`,
  registers `eax=1 ebx=000001e0 ecx=00000000 edx=esi=0022bd64 edi=00000280`, stack top
  `0042fbcf, 00000280, 0022bd64, 0000017c, 0000007a, 00000248, 00000132`.
- It happens while the launcher creates its third dialog after the intro movie
  (`#32770` with one Button and nine Statics, three of them hidden); the movie's
  640x480x16 lease was granted and revoked about 30 s earlier and the desktop was
  already restored. No surface Lock, Flip or loss is involved at the time of the crash.

### The binary (retail Half-Life 1998, `hl.exe` from the CD's InstallShield 5 cabinet)

- `0x436900` is a whole function: `mov eax,[ecx+0x50]; ret` (a getter). It was called
  with `ecx = 0`.
- The caller is `0x42fb90`, which returns at `0x42fbcf` (the stack top): it reads
  `ecx = [this+0x5c]` and calls the getter. The RECT on its frame,
  `{380,122,584,306}`, is control 1056 of dialog 149 (`253,75 136x113` dialog units in
  8-point MS Sans Serif), the gamma preview frame.
- `0x42fb90` is reached only from the dialog's `WM_PAINT` handler (`0x42f500`) and its
  `WM_ERASEBKGND` handler (`0x42fdb0`), found through the class's MFC message map
  (`AFX_MSGMAP` at `0x4a5af0`, `GetMessageMap` at `0x42eab0`, vtable `0x4a5bd8`).
- The dialog is IDD 149 (video options: screen size, gamma and glare sliders, Done).
  Its `OnInitDialog` (`0x42eac0`) calls `CDialog::OnInitDialog`, then
  `CWnd::MoveWindow(x, y, 640, 480, TRUE)` (`USER32!MoveWindow`), and only afterwards
  allocates the three slider objects and stores the first at `[this+0x5c]`
  (`0x42eb94`). The template has no `WS_VISIBLE`: the dialog is hidden during
  `WM_INITDIALOG`.

### Cause

CiukiOS `MoveWindow(..., TRUE)` calls `UpdateWindow`, and `UpdateWindow` (`update_now`)
sent `WM_PAINT` to the hidden top-level dialog, because CiukiOS lets hidden top-level
windows paint their own surface (`u32_paintable`, q3exec4). The dialog's `OnPaint` then
read the slider that `OnInitDialog` had not created yet. Windows sends nothing there:

- Wine 10.0 `server/window.c`: `get_window_update_flags` returns no flags unless
  `is_visible(win)` (window and every ancestor `WS_VISIBLE`, no minimized parent), and
  the `redraw_window` request returns "nothing to do" for a window that is not
  visible, so a hidden window has no update region and gets no `WM_PAINT`.
- Wine 10.0 `dlls/win32u/dce.c` `update_now`/`erase_now` send `WM_PAINT`/
  `WM_ERASEBKGND` only for what `get_update_flags` returns.
- Microsoft `UpdateWindow`: "sends a WM_PAINT message ... if the window's update region
  is not empty". Microsoft `MoveWindow`: with bRepaint TRUE it calls `UpdateWindow`;
  with FALSE "no repainting of any kind occurs" (Wine 10.0 `dlls/win32u/window.c`
  `NtUserMoveWindow`: `SWP_NOREDRAW`).

The 640/480 values in the registers are `MoveWindow`'s size, live in USER's frames
during the nested paint.

### Fix (the class: synchronous paint/erase of windows Windows does not paint)

- `sdk/win32/user32/paint.c` `update_now` (UpdateWindow, `RedrawWindow(RDW_UPDATENOW)`,
  `MoveWindow(TRUE)`): returns at once unless `IsWindowVisible`.
- `sdk/win32/user32/paint.c` `u32_erase_window` (`RDW_ERASENOW`, `GetUpdateRect`/
  `GetUpdateRgn` with bErase, the erase in `SetWindowPos`): no `WM_ERASEBKGND` unless
  `IsWindowVisible` (it used `u32_paintable`, true for hidden top-level windows).
- `sdk/win32/user32/windows.c` `MoveWindow`: bRepaint FALSE moves with `SWP_NOREDRAW`
  (it moved with redraw and erased synchronously).

Second round (lead decision on 7e7ce371a): the message queue follows Windows too.
`u32_paintable` is now "the window and its ancestors are visible" for every window, so
no `WM_PAINT` is generated for a hidden top-level window (`PeekMessage`/`GetMessage`,
`QS_PAINT` in `u32_mark`, `UpdateWindow`). Wine 10.0 `server/window.c`
`get_window_update_flags` (`if (!is_visible( win )) return 0`); Microsoft
[Window Features, Window Visibility](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#window-visibility):
the system does not draw a hidden window.

Why q3exec4 had kept it (commit `7ee8525b1`, `docs/design/win32-personality-contract.md`
"q3exec4"): that round stopped painting hidden *children* (VISE's hidden option check
boxes); top-level windows were left painting while hidden only so that their first frame
would be ready at the show, with no Windows behaviour behind it. That case now works the
Windows way: the update region is kept, the show (`ShowWindow`, `SetWindowPos`
`SWP_SHOWWINDOW`, `CreateWindowEx` with `WS_VISIBLE`) invalidates the whole window,
erases it at once (`WM_ERASEBKGND`, Wine `set_window_pos`) and its first `WM_PAINT`
comes from the queue; user32 sends damage to the desktop only for visible windows
(`flush`), so nothing reached the screen earlier anyway. A hidden top-level window's own
DC still draws into its surface (nobody sees it; the show repaints it whole).

### DirectDraw audit (the directive's suspected class)

`sdk/win32/ddraw`: `Lock` returns `DDERR_SURFACELOST` for a lost surface before touching
the description, derives `lpSurface` from the surface's own bits (allocated at creation,
rotated by Flip only while unlocked), and `Unlock`, `GetDC`, `Blt`, `Flip`, `IsLost`,
`Restore` and `GetBltStatus` report loss. One deviation was found and fixed: a lock
that failed after the lost check (busy, still drawing, invalid rectangle) left the
caller's previous `lpSurface` in the description. Wine 10.0 `dlls/ddraw/surface.c`
`surface_lock` sets `lpSurface = NULL` before those checks ("Windows zeroes this if the
rect is invalid"), after `ddraw_surface7_Lock`'s `DDERR_SURFACELOST` return. CiukiOS now
does the same (`lock_surface`).

### Review fixes (fourth round)

- **A shown window repaints all its children.** A window becoming visible
  (`SWP_SHOWWINDOW`, top-level ones included) goes through `u32_child_shown`: it and every
  visible child are invalidated whatever `WS_CLIPCHILDREN` says (Wine 10.0
  `server/window.c` `set_window_pos`: `redraw_window(..., RDW_INVALIDATE | RDW_ERASE |
  RDW_FRAME | RDW_ALLCHILDREN)`). Before, a top-level show did `InvalidateRect` only, so a
  control shown while its `WS_CLIPCHILDREN` dialog was hidden (its style bit alone is set)
  was never painted, and show/hide/show skipped children. The frame flag
  (`internal_paint`) stays for children: a top-level frame is the desktop's.
- **Created hidden, shown after `WM_CREATE`.** `CreateWindowEx` keeps `WS_VISIBLE` out of
  the window style through `WM_NCCREATE`/`WM_CREATE` (Wine 10.0 `win32u/window.c`
  `create_window`: `style = cs.style & ~WS_VISIBLE`, then `NtUserShowWindow`); the
  `CREATESTRUCT` keeps the requested style, the desktop's CREATE packet is hidden, and the
  show after `WM_CREATE` (`WM_SHOWWINDOW`, `SWP_SHOWWINDOW`) places a top-level window on
  the desktop and activates it as `ShowWindow(SW_SHOW)` does; a `WM_CREATE` that showed the
  window itself skips it. A `WM_CREATE` that moves itself with repaint or calls
  `UpdateWindow` gets no `WM_PAINT` (the Half-Life crash class).
- **First frame on show: recorded, not changed.** Erasing into the surface before the
  desktop placement would send `WM_ERASEBKGND` before activation; Wine's `set_window_pos`
  activates first and erases after (`erase_now` after `WM_CHILDACTIVATE`/activation, before
  `WM_WINDOWPOSCHANGED`), which CiukiOS follows. The erased pixels reach the desktop on the
  thread's next flush (at most one 17 ms frame, or at once when the thread waits).
- **Patch 0023:** hidden and system folders are left out (as `DlgDirList(DDL_DIRECTORY |
  DDL_EXCLUSIVE)` left them, `controls.c` `dir_fill`); a current directory that is not on a
  drive (UNC) keeps `DlgDirListW`'s bracketed list, and a double click on its `[name]`
  opens it relatively, as before; the subfolders are sorted with `qsort` (`lstrcmpiW`).
  New patch hash `74d0f5ccd0b4365d…` in `config/wine-upper.json` and the audit table.
- Tests: `test_show_children_and_create_hidden` (user32) fails on 7f9e6b512 at
  `user32_test.c:2175` (child not repainted on show) and, with only the creation change
  reverted, at `user32_test.c:2187` (`WS_VISIBLE` in `GWL_STYLE` during `WM_NCCREATE`/
  `WM_CREATE`); `fd31_tree_test.c` with 7f9e6b512's 0023 fails on the hidden `SYSDATA`
  folder and the UNC list (lines 216, 282, 284).

## 2. Installer Browse dialogs

- **Half-Life (InstallShield 5):** the Browse dialog is `_isres.dll` template 10500
  ("Scelta cartella", 168x165 DLU) with the standard old-style `FILEOPENORD` control IDs
  (`lst2`=1121 `LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_SORT`, `cmb2`=1137 owner-drawn
  drives, `lst1`/`cmb1`/`chx1`/`pshHelp` hidden or placed at negative coordinates, `edt1`
  at x=-142), i.e. comdlg32's Windows 3.1-style dialog (Wine 10.0
  `dlls/comdlg32/filedlg31.c`, reused). fx-claude-w32ui fixed `DlgDirList`, the
  fixed-height measure and the owner-drawn combo.
- **What Windows draws (sources reachable from this host):** Microsoft uses its Windows
  3.1 code for old-style dialogs
  ([The Old New Thing, 2018-09-17](https://devblogs.microsoft.com/oldnewthing/20180917-00/?p=99745);
  [Open and Save As dialog boxes](https://github.com/MicrosoftDocs/win32/blob/docs/desktop-src/dlgbox/open-and-save-as-dialog-boxes.md):
  an old-style box is `OFNHookProcOldStyle` without `OFN_EXPLORER`). Wine bug 48589
  (February 2020, comdlg32; the report and the patch thread
  [wine-devel 2020-02 160457](https://www.winehq.org/pipermail/wine-devel/2020-February/160457.html)
  are behind a browser check from here and are known through search abstracts only)
  states that Windows shows the drive root and every folder of the current path, each
  indented one level deeper, then the current folder's subfolders, **with the plain
  folder names, without square brackets**, and that an application hook (HP
  ChemStation) reading the list strings fails on Wine's bracketed `[name]` and `[..]`.
  Current Wine master `filedlg31.c` (fetched 2026-11-08) still has the flat list.
  No Microsoft primary text describing the list's items, icons or indentation was found.
- **Implemented (lead decision 2026-11-08, third round):** Windows' layout with plain
  names. `third_party/wine/patches/0023-comdlg32-fd31-folder-tree.patch` (upper recipe,
  after 0017, `dlls/comdlg32/filedlg31.c` only):
  - `FD31_FillFolders` fills `lst2` with `LB_INSERTSTRING` (no `LBS_SORT` effect): the
    drive root as the current directory spells it (`C:\`), each folder of the path,
    the current folder last of them (selected), item data `MAKELONG(level, 1)`; then the
    current folder's subfolders from `FindFirstFileW` (no `.`/`..`, no files), sorted with
    `lstrcmpiW`, item data `MAKELONG(level + 1, 0)`. `stc1` still gets the path from
    `DlgDirListW` (called without a list).
  - `FD31_WMDrawItem`: the row is cleared, the icon (`hFolder2` open for path items,
    `hFolder` closed for subfolders) drawn at `left + level * 8`, the name at
    `icon + fldrWidth`; the selection highlight and focus rectangle cover the name.
  - `FD31_DirListDblClick` opens `FD31_FolderPath`: items 0..i joined for a path item,
    the current folder plus the name for a subfolder.
  - Evidence: Wine bug 48589 (Windows XP/7/10, an HP ChemStation hook failing on Wine's
    bracketed names). A Microsoft page with the exact item layout was not found; the
    8-pixel indent and the name-only highlight are CiukiOS choices.
  - Upper record: `scripts/win32/wine_upper.py` `PATCHES` and `config/wine-upper.json`
    `recipe.patches` list the patch with its hash, the generated table in
    `docs/design/win32-wine-dependency-audit.md` shows it. `config/wine-d3d.json`
    `patches` is re-recorded by the next `--d3d-build`.
  - Upper re-record (img33, 2026-11-08): two upper builds give 22 identical PE hashes;
    only `comdlg32.dll` changes, from `176fcef6ffd2e78b…` to
    `fc0abf6318de3dc18bc187392816b9530db3279a63b22bb0ea6bf6b800b1c7d0` (`file_bytes`,
    `size_of_image` 999,424, memory figures, resource entries and every other DLL base
    unchanged); its import table gains one KERNEL32 and one MSVCRT import, both present
    in the core, so the audit adds no decision row. `wine_upper.py record`, then the
    exact-hash H0 binding, H1 DllMain and upstream conformance runs, then
    `record-evidence`: H0 binds all 21 reused PEs and H1 loads all 21 with every attach
    TRUE and attach/detach sets equal; the comdlg32 H0/H1 rows are identical to the
    previous evidence (8 DllMains attach and detach), and comdlg32 is qualified and staged
    again (19 qualified). Conformance: `comdlg32:finddlg`, `printdlg` completed as
    before, the new `fontdlg` row completed, and `filedlg` still crashes on the adapter
    (c0000005, as recorded before 0023).
- **Quake III demo (VISE):** the engine (`vise32ex.dll`, unpacked at run time into
  `C:\WINDOWS\TEMP\~visNNNN`) imports shell32, comctl32 and comdlg32 (H1 run log,
  DLLMAIN records); its packing is not raw deflate, so the Browse API was not identified
  statically. The img31c log has no Browse click in the VISE run.
- The section 1 fix also applies to installers: dialogs laid out with
  `MoveWindow(..., TRUE)` or `SetWindowPos` in `WM_INITDIALOG` are no longer painted
  while hidden, and `MoveWindow(..., FALSE)` repaints nothing.

## 3. Tests

- `tests/host/win32/user32/user32_test.c` `test_hidden_no_sync_paint`: an MFC-style
  dialog without `WS_VISIBLE` calls `MoveWindow(TRUE)`, `UpdateWindow`,
  `RedrawWindow(RDW_UPDATENOW)`, `RDW_ERASENOW`, `GetUpdateRect(TRUE)` and then pumps its
  queue in `WM_INITDIALOG`, and must get no `WM_PAINT`/`WM_ERASEBKGND` before it is
  ready; the queue holds no `WM_PAINT` for it while hidden; `ShowWindow` erases it at
  once and its first `WM_PAINT` comes from the queue; a hidden top-level window keeps
  its update region and paints after its show; a hidden child gets nothing;
  `MoveWindow(FALSE)` on a visible window sends nothing and leaves no update region;
  `MoveWindow(TRUE)` paints it. Old code: `user32_test.c:2086` (before 7e7ce371a) and
  `user32_test.c:2091` (on 7e7ce371a: the pump in `WM_INITDIALOG` delivered `WM_PAINT`).
- q3exec4 scenario: `tests.host.win32.dialogs.test_dialogs` `test_vise_wizard_pages`
  (hidden option check boxes drawn nowhere, pages shown and painted) passes.
- `tests/host/win32/wine/test_fd31_tree.py` (`fd31_tree_test.c`, `fd31_prelude.h`): the
  pinned `filedlg31.c` with the recipe's comdlg32 patches, compiled natively with
  ASan/UBSan against Wine's headers and stand-ins for USER, GDI and the file system (no
  PE build): at `C:\GIOCHI\HALF-LIFE` the list is `C:\`, `GIOCHI`, `HALF-LIFE` (levels
  0-2, open, the last selected) then `Bshift`, `cstrike`, `valve` (level 3, closed); no
  bracketed name; icon and text x per level; double clicks open `C:\GIOCHI`, its
  subfolder, the root and `C:\Programmi` with the list rebuilt each time. Without 0023
  the same unit fails (`[..]`, `[valve]` ...), asserted by the second test.
- `tests/host/win32/ddraw/engine.c`: a busy lock and an out-of-range lock return
  `lpSurface` NULL. Old code: `engine.c:310` fails (`!lock.old.pixels`).

## 3a. Integration breaks of the candidate (full Win32 run)

- `test_dialogs` setUpClass: `printer.inc` (fx-bc-pr, merged in `ee3ccf070`) defined
  `GetSystemTime`, which `user32/user32_test.c` line 56 already defines (weak) in the same
  translation unit (`harness.c` includes `user32_test.c`). The definition in
  `printer.inc` is removed; 27 tests OK.
- `test_ddraw` indexed PE replay: the replay links the production gdi32 objects, whose
  fx-bc-pr printing code imports `KERNEL32!GetSystemTime` (`printing.c`) and
  `FreeLibrary` (`printprops.c`); the replay's `pe_support.c` stubs gained both. 19 OK.
- `test_d3d` `NativeRenderingTests` and `test_installer_ui`: missing build products in a
  fresh worktree, not code breaks. The first needs the pinned Wine Direct3D sources
  (`bash scripts/win32/build-wine-dlls.sh --d3d-build`, output `build/win32/d3d`), the
  second the production providers (`make CAP= apps` for `build/apps/win32`, `make CAP=
  upper` for `build/win32/upper/pe`). Both now skip with that reason, as their sibling
  classes already did, instead of erroring.

## 4. What the next trial must show

- Half-Life: Configuration, then the video options dialog opens; no
  `[win32] crash ... module=hl.exe+00036900`; `[desktop] window pid=N ... state=shown`
  for the `#32770` window whose children are one Button and nine Statics.
- Half-Life installer Browse and VISE Browse: `[user32] create ... class=` records of the
  dialog's children (`ListBox`/`ComboBox` for comdlg32's old-style dialog,
  `SysTreeView32` for `SHBrowseForFolder`) to settle which dialog VISE uses.
