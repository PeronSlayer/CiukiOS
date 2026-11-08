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

Decision: the queue keeps delivering `WM_PAINT` to hidden top-level windows (q3exec4: a
top-level window renders its first frame before the desktop shows it). Windows never
does; a program that pumps messages inside its `WM_INITDIALOG` would still see one.
Changing it touches the desktop's first-frame contract and is left to the lead.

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

## 2. Installer Browse dialogs

- **Half-Life (InstallShield 5):** the Browse dialog is `_isres.dll` template 10500
  ("Scelta cartella", 168x165 DLU) with the standard old-style `FILEOPENORD` control IDs
  (`lst2`=1121 `LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_SORT`, `cmb2`=1137 owner-drawn
  drives, `lst1`/`cmb1`/`chx1`/`pshHelp` hidden or placed at negative coordinates, `edt1`
  at x=-142), i.e. comdlg32's Windows 3.1-style dialog (Wine 10.0
  `dlls/comdlg32/filedlg31.c`, reused). fx-claude-w32ui fixed `DlgDirList`, the
  fixed-height measure and the owner-drawn combo. Wine's `FD31_WMDrawItem` still draws a
  flat list (`[..]`, `[name]`, one closed-folder icon). Windows uses its Windows 3.1 code
  for old-style dialogs ([The Old New Thing, 2018-09-17](https://devblogs.microsoft.com/oldnewthing/20180917-00/?p=99745)),
  which shows the current path as an indented hierarchy; the only description found is
  a Wine bug report ([wine-bugs 2020-02](https://www.winehq.org/pipermail/wine-bugs/2020-February/529101.html))
  that also says applications' hooks read the bracketed names (the page could not be
  opened from this host, behind a browser check; known only from a search summary,
  so it is not a basis for a change). Without a primary
  Windows 98 description and without the hook's expectations measured, no change was
  made to the reused comdlg32 in this lane.
- **Quake III demo (VISE):** the engine (`vise32ex.dll`, unpacked at run time into
  `C:\WINDOWS\TEMP\~visNNNN`) imports shell32, comctl32 and comdlg32 (H1 run log,
  DLLMAIN records); its packing is not raw deflate, so the Browse API (`SHBrowseForFolder`
  over Wine `brsfolder.c` and comctl32's tree view, or comdlg32) was not identified
  statically. The img31c log has no Browse click in the VISE run (no window created
  between the destination page's show and close).
- The section 1 fix also applies to installers: dialogs laid out with
  `MoveWindow(..., TRUE)` or `SetWindowPos` in `WM_INITDIALOG` are no longer painted
  while hidden, and `MoveWindow(..., FALSE)` (layout code, USER's own MessageBox)
  repaints nothing.

## 3. Tests

- `tests/host/win32/user32/user32_test.c` `test_hidden_no_sync_paint`: an MFC-style
  dialog without `WS_VISIBLE` calls `MoveWindow(TRUE)`, `UpdateWindow`,
  `RedrawWindow(RDW_UPDATENOW)`, `RDW_ERASENOW` and `GetUpdateRect(TRUE)` in
  `WM_INITDIALOG` and must get no `WM_PAINT`/`WM_ERASEBKGND` before it is ready; then a
  hidden top-level window and a hidden child; `MoveWindow(FALSE)` on a visible window
  sends nothing and leaves no update region; `MoveWindow(TRUE)` paints it. On the old
  code: `user32_test.c:2086` fails (`!hidden_early && !hidden_paints && !hidden_erases`).
- `tests/host/win32/ddraw/engine.c`: a busy lock and an out-of-range lock return
  `lpSurface` NULL. On the old code: `engine.c:310` fails (`!lock.old.pixels`).

## 4. What the next trial must show

- Half-Life: Configuration, then the video options dialog opens; no
  `[win32] crash ... module=hl.exe+00036900`; `[desktop] window pid=N ... state=shown`
  for the `#32770` window whose children are one Button and nine Statics.
- Half-Life installer Browse and VISE Browse: `[user32] create ... class=` records of the
  dialog's children (`ListBox`/`ComboBox` for comdlg32's old-style dialog,
  `SysTreeView32` for `SHBrowseForFolder`) to settle which dialog VISE uses.
