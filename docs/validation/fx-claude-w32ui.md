# fx-claude-w32ui: Win32 window pipeline latency and the Choose Folder dialog

Date: 2026-11-05. Branch `wt/fx-claude-w32ui` (from `wt/beta-img25`).
Evidence: the trial serial logs `build/codex/t23-img23-BOOT.LOG`,
`t23-img24-BOOT.LOG`, `t23-img25-BOOT.LOG` (reference laptop, Pentium
III-M, SuperSavage, 1024x768x32, 2D-accelerated desktop), read with
`/usr/bin/grep -a`; the production USER/GDI sources under `sdk/win32`; the
desktop compositor under `apps/desktop`; Wine 10.0 (`build/downloads/
wine-10.0.tar.xz`, tag `wine-10.0`, the commit pinned in
`third_party/wine/README.md`) as the reference implementation of the Windows
behaviour, with Microsoft's documentation where cited.

The owner's img25 report: Windows applications lag (window movement and
redraw) and the Half-Life installer's "choose destination / browse folder"
dialog showed its elements incorrectly. The Half-Life installation itself is
in the img24 log (pid 14, `_INS7498._MP`, InstallShield 5, Italian); img25
holds the Quake III Arena demo installer (Vise) and `quake3.exe`.

## 1. Latency profile from the logs

### 1.1 Compositor and present (SuperSavage, `[desktop] accel` records)

Per `accel` record with at least 10 presents: presents, composite per
present, present per present, LFB bytes per frame, scene pixels.

| Trial | Interval | presents | composite us | present us | LFB B/frame | scene px |
| --- | --- | --- | --- | --- | --- | --- |
| img25 | Q3A Setup first pages | 24 | 10958 | 5000 | 98030 | 1119844 |
| img25 | Q3A Setup copy | 17 | 764 | 1411 | 33383 | 180408 |
| img25 | Q3A Setup pages | 33 | 1484 | 666 | 13046 | 126400 |
| img25 | quake3 start | 29 | 379 | 482 | 259744 | 269260 |
| img24 | Half-Life autorun | 12 | 17250 | 6000 | 112188 | 845188 |
| img24 | InstallShield pages | 35 | 2085 | 3257 | 22427 | 473046 |
| img24 | InstallShield copy | 27 | 407 | 888 | 25546 | 221285 |
| img23 | Q3A Setup first pages | 52 | 6115 | 3596 | 621889 | 3119606 |

Totals: img25 139 presents, 2.6 ms composite and 1.4 ms present per
present on average, 59 KB of LFB writes per frame, 21 accelerated copies,
36 fills, 48 software row writes; img24 647 presents, 0.65 ms / 0.63 ms,
52 KB per frame, 479 copies, 43 fills, 90 writes. A full-window first
composition of a dialog costs 11-17 ms on this machine; a steady-state
frame 0.4-2 ms. The desktop's pipeline is not where a visible lag of
hundreds of milliseconds comes from.

### 1.2 Start-up (`first-frame`: window = process start to CREATE_WINDOW, paint = CREATE_WINDOW to first frame, present = frame to screen)

| Program | window ms | paint ms | present ms | total ms |
| --- | --- | --- | --- | --- |
| Q3A Setup (Vise), img25 | 4156 | 1570 | 4 | 5730 |
| Q3A Setup, img24 / img23 | 3506 / 4611 | 1119 / 1130 | 22 / 22 | 4647 / 5763 |
| Half-Life autorun, img24 | 5155 | 1315 | 12 | 6482 |
| Half-Life Setup (InstallShield), img24 | 11223 | 9561 | 231 | 21015 |
| Quake 3 Console, img24 | 1326 | 2132 | 34 | 3492 |

The InstallShield engine ran its script at 725-793 ms of user time per
second for the four seconds before its first frame (`[win32] activity
pid=14 ... user_ms=748..793`): the 9.5 s "paint" is the installer
initialising, not USER. The `not-responding` records of img24 (14, pings
6-7, up to 4.4 s busy at 115-121 s) are the same phase. Start-up belongs to
`fx-fluid2`; it is not the interactive lag.

### 1.3 Where an interactive thread waits (`[win32] activity`, per-second samples)

| Thread | seconds | user ms | kernel ms | blocked ms | longest wait categories |
| --- | --- | --- | --- | --- | --- |
| InstallShield pid 14 (img24) | 233 | 19073 | 13823 | 205017 | Wait 177, IPCReceive 38, ReadFile 7, WriteFile 4 |
| Q3A Setup pid 12 (img25) | 1048 | 22078 | 47205 | 1155890 | Wait 909, WriteFile 57, CreateFile 35, IPCReceive 29 |
| Q3A Setup pid 11 (img23) | 158 | 22284 | 46667 | 74066 | WriteFile 56, CreateFile 34, IPCReceive 32 |

`IPCReceive ... peer=6:w32srv` and `peer=3:registry` are the synchronous
registry and directory round trips (Reg* through w32srv, `W32R_*` through
the directory). No USER syscall of a Win32 thread ever crossed the
`syscall-slow` threshold in the three logs; the `syscall-slow pid=6 ...
name=Service action=7` records are w32srv's own `W32_SVC_WAIT` idle wait
(5 s timeout), not work.

### 1.4 Desktop stalls (img25: 28 records; img24: 2; img23: 2)

`[desktop] stall stage=ipc worker=idle/idle no_frame_ms=504..1107
input_pending=1 work_pending=1 wait=ipc-recv|heartbeat` at 74-85 s (the Q3A
installer copying files, `kernel_ms` 550-650 per second in WriteFile) and
at 1326-1346 s (quake3 start and exit, with `vfs_hold drive=C ms=104..310
task=desktop#49/#50 op=stat|read site=native`). The desktop produced no
frame for half a second to a second while input was pending. This is a
separate class (the desktop process waiting on the VFS or the scheduler
while a Win32 process saturates the disk) and is left to the next trial
with the records to look for (section 5); it does not explain a lag that
the owner also sees on an idle installer page.

### 1.5 The client pipeline as coded (sdk/win32/user32), per operation

- `BeginPaint`/`EndPaint`: no desktop round trip. The window's surface is
  shared memory; `ReleaseDC` adds the touched rectangles to the root
  window's damage and `u32_flush` sends one fire-and-forget `DESK_DAMAGE`
  per rectangle. Kernel entries: two `W32_MSG_MARK` (BeginPaint, flush).
- `InvalidateRect`: one `W32_MSG_MARK` kernel entry per call, recursing
  into the children of a parent without `WS_CLIPCHILDREN` (a dialog with N
  children: N+1 entries).
- `PeekMessage`: `u32_pump` (one MARK), `u32_mark` (one MARK),
  `W32_MSG_SELECT`, `W32_MSG_INPUT_IDLE`, `u32_mark` again: four to five
  kernel entries per call, no IPC.
- `SetWindowPos`/`ShowWindow` on a top-level window: one to three
  synchronous desktop round trips (`DESK_V3_PLACE`, `DESK_V3_WINDOW_ORDER`,
  `DESK_V3_LIMITS`), each polled with a 1 ms pause, plus one synchronous
  directory RPC to w32srv (`W32R_WINDOW_SET`) per placement.
- A window dragged at the desktop: the compositor copies the window with
  the accelerator (fx-26) and sends `DESK_CONFIGURE` per pointer motion;
  the client repaints nothing (fx-hlrun) but, before this change, made the
  `W32R_WINDOW_SET` round trip to w32srv on every motion event.
- Damage pacing: `u32_flush` sends at most one batch per 17 ms and, before
  this change, nothing sent a batch held by the pacing once the thread
  stopped drawing: a thread blocking in `GetMessage` within 17 ms of its
  last batch left its newest frames unpublished until the next event woke
  it (a pointer move). On a dialog whose controls paint through their own
  `WM_PAINT` messages within 17 ms of the parent's, the first batch shows
  the parent and the rest of the controls appear when the pointer moves.
  Windows 98 USER/GDI has no such hold: the bits of a released DC are on
  the screen.

## 2. Defects found and fixed

### 2.1 Paced damage held across the idle wait (lag class: redraw completes on the next event)

`sdk/win32/user32/paint.c`: `u32_flush` keeps its 17 ms pacing while the
thread keeps drawing; `u32_flush_now` publishes regardless.
`sdk/win32/user32/messages.c`: `MsgWaitForMultipleObjectsEx` publishes
before every blocking kernel wait (every `GetMessage`, `WaitMessage`,
modal loop and `MsgWaitForMultipleObjects` goes through it);
`peek_message` publishes when the queue is empty (the idle point of a
`PeekMessage` loop, and of `GetMessage` before it waits). The desktop
composes at its own frame rate (`next_frame_ns`), so the client pacing
only ever saved IPC volume; it now saves the same while drawing continues
and costs nothing at the idle point.

Regression: `tests/host/win32/user32/idle_test.inc`
`test_damage_before_wait` (virtual clock): a frame 5 ms after a published
one is still paced while the thread runs, is published before the kernel
wait of `MsgWaitForMultipleObjectsEx` (counted inside the hooked
`W32_WAIT`), and before an empty `PeekMessage` returns. On the old code
the check `damage_waits>=1 && damage_at_wait==first+1` fails (recorded
run, line 369).

### 2.2 A synchronous w32srv round trip per placement (lag class: window drag waits behind the server)

`sdk/win32/user32/runtime.c` `u32_sync_window`: the directory record
(handle, pid, tid, parent, class atom, style, title: no position) is sent
only when its content changed (the last sent fields and title kept in
the window, `internal.h` `synced`/`synced_record`/`synced_title`,
compared by bytes); the visible-area cache
(`u32_display_cache`) still follows every placement. Every
`u32_set_window_pos` called it unconditionally, so a drag made one
synchronous RPC to the single-threaded w32srv per `DESK_CONFIGURE`, i.e.
per pointer motion, and waited behind whatever it was doing (an
installer's registry writes go through the same server). w32srv has no
resync path that rewrites records (the only writer is `u32_sync_window`,
the allocation is `W32R_WINDOW_ALLOC` at creation), so a skipped unchanged
record is never missing.

Regression: `idle_test.inc` `test_placement_directory_traffic`: a move and
a resize send no `W32R_WINDOW_SET` (counted in a hooked `u32_backend.rpc`),
hide sends one, show one. With the record check disabled the check
`window_sets==0` fails (recorded run, line 399). The record comparison
itself: section 2.5.

### 2.3 The Choose Folder dialog (rendering class: comdlg32's Windows 3.1-style file dialog on our controls)

The dialog is comdlg32 (Wine 10.0 `dlls/comdlg32/filedlg31.c`, a reused
upper DLL) opened by InstallShield 5 through `GetSaveFileName` with its own
template and hook (log: the window is first titled `Save_As`, then `Scelta
cartella`; controls Edit `edt1`, ListBox `lst2`, ComboBox `cmb2`, three
Buttons, hidden `lst1`/`cmb1`). FD31 needs: `DlgDirListComboBoxW(cmb2,
"", DDL_DRIVES | DDL_EXCLUSIVE)`, `DlgDirListW(lst2, "*.*", DDL_EXCLUSIVE
| DDL_DIRECTORY)` after `SetCurrentDirectoryW`, `WM_MEASUREITEM` answered
with 16 (its 16x16 folder and drive icons, `fldrHeight`), owner-drawn
`lst2` (`LBS_OWNERDRAWFIXED`) and `cmb2` (`CBS_OWNERDRAWFIXED`) drawn in
`WM_DRAWITEM` with `ExtTextOutW(ETO_OPAQUE | ETO_CLIPPED)` and `DrawIconEx`,
the drive icons chosen by `GetDriveTypeA`. Three defects, each reproduced
on the host:

1. `DlgDirList` (`sdk/win32/user32/wide.c` `dir_list`, `controls.c`
   `dir_fill`). `DDL_DRIVES | DDL_EXCLUSIVE` still scanned `*.*` of the
   current directory and `DDL_EXCLUSIVE` listed every file without a
   read-only/hidden/system attribute, so the drive combo held the current
   directory's files ahead of `[-c-]` and FD31's `CB_SETCURSEL n` (n
   counted from drives) selected a file name as the current drive; the
   directory list held files among the directories. Fixed to the Windows
   semantics as Wine 10.0 implements them (`dlls/user32/listbox.c`
   `LISTBOX_Directory`, `LISTBOX_FindFileStrPos`; `dlls/user32/dialog.c`
   `DIALOG_DlgDirListW`) and Microsoft documents (DlgDirList, `DDL_*`):
   `DDL_DRIVES | DDL_EXCLUSIVE` lists drives only, with no directory scan;
   with `DDL_EXCLUSIVE` a file is listed only with a requested
   read-only/hidden/system/archive attribute ("includes only files with
   the specified attributes"), so `DDL_DIRECTORY | DDL_EXCLUSIVE` is the
   directories alone; without it hidden and system files need their flag
   while read-only and archive files are always listed (the DOS Find First
   search attribute ignores those two bits); items are inserted in file
   order whatever the sort style (files, then `[directory]`, then
   `[-drive-]`, each case-insensitively); a drive is listed when
   `GetDriveTypeA` of its root is above `DRIVE_NO_ROOT_DIR`
   (`GetLogicalDrives` when unavailable); `DlgDirList` with `DDL_DIRECTORY`
   sends two requests (the files of the specification unless exclusive,
   then every directory and drive exclusively with `*.*`), `DDL_DRIVES`
   alone implies `DDL_EXCLUSIVE`, a specification naming an existing
   directory makes it current and lists everything, and the caller's
   specification comes back upper-cased.
   Decision: Wine lists, with `DDL_EXCLUSIVE` and no attribute bits, a
   file whose read-only/hidden/system/archive bits are all clear (equality
   test); Microsoft's text excludes it, and the Windows 3.1-style dialog
   expects a directories-only list, so the requested-attribute rule was
   taken. The old `upper.inc` expectation that `DDL_DIRECTORY` with
   `*.TXT` lists only `A.TXT` encoded the old behaviour; Windows and Wine
   list `[SUB]` too, and the test now expects both.
2. Fixed-height owner-drawn lists were never measured
   (`controls.c`): `WM_MEASUREITEM` went out only for
   `LBS_OWNERDRAWVARIABLE`, so FD31's 16 px rows stayed at the font height
   (13 px for the dialog font): 16x16 icons overdrew the next row and the
   next row's opaque text rectangle cut them, and `font_changed` reset even
   an answered height on `WM_SETFONT`. Now (Wine 10.0
   `dlls/user32/listbox.c` `LISTBOX_Create`, `LISTBOX_SetFont`;
   `dlls/user32/combo.c` `CBGetTextAreaHeight`): a `LBS_OWNERDRAWFIXED`
   list box is measured once at creation (`ODT_LISTBOX`, its ID, itemID
   -1); an owner-drawn combo box is measured for its field (`ODT_COMBOBOX`,
   itemID -1, field = answer + 6) and, when fixed, once more with itemID 0
   for every list item; the drop-down list takes the combo's height;
   owner-drawn lists and combos keep the measured heights through
   `WM_SETFONT`.
3. The drop-down list of an owner-drawn combo opened blank
   (`controls.c` `combo_message`): the `ComboLBox` popup is owned by the
   combo and sent its `WM_DRAWITEM`/`WM_MEASUREITEM`/`WM_COMPAREITEM`/
   `WM_DELETEITEM` to the combo, which did not handle them (`WM_DELETEITEM`
   and `WM_COMPAREITEM` even went to the popup's NULL parent). The combo now
   names itself (`ODT_COMBOBOX`, its ID, itself as `hwndItem`) and forwards
   them to its parent, as Wine's `COMBO_WndProc` and Windows 98 USER do.

Regressions: `tests/host/win32/dialogs/dialogs.inc` `test_lists` (fixed
owner-draw measure at creation with its CtlType/CtlID/itemID, height kept
through `WM_SETFONT`, `LB_GETITEMRECT` rows of 20 px, draw records naming
the list; owner-drawn combo creation measure, field draw with
`ODS_COMBOBOXEDIT`, drop-down rows drawn through the parent naming
`ODT_COMBOBOX`, the combo's ID and the combo as `hwndItem`); `upper.inc`
`test_upper_user` (`DDL_DRIVES | DDL_EXCLUSIVE` gives `[-c-]` alone,
`DDL_DIRECTORY | DDL_EXCLUSIVE` gives `[SUB]` alone, `*.TXT` with
`DDL_DIRECTORY | DDL_DRIVES` gives `A.TXT`, `[SUB]`, `[-c-]` in that order
in an unsorted list, `*.*` gives `A.TXT`, `B.DOC`, `[SUB]`, `[-c-]`). The
dialogs harness gained a `GetDriveTypeA` fake (C: fixed). On the old code
`dialogs.inc:815` and `upper.inc:1055` fail (recorded runs).

The folder icons: `LoadImageA(COMDLG32_hInstance, "FOLDER", IMAGE_ICON,
16, 16, LR_SHARED)` goes through `icons.c` `group_icon` (named
`RT_GROUP_ICON`, closest size) and `DrawIconEx` with `DI_NORMAL`; both
paths are exercised by the existing user32 and dialogs fixtures (`TRACE
DrawIconEx`, `test_upper_user` icon extraction) and were not changed.

### 2.4 Pre-existing: the dialogs harness did not link on `wt/beta-img25`

`tests/host/win32/dialogs` includes `user32_test.c`, which since
fx-os-metaview (img18) includes `metaview_test.h` with calls into WordPad
and libdeskui objects the dialogs link never had: `undefined reference to
du_clip_get ... wp_rtf_read`. The include and the call are now under
`#ifndef U32_TEST_EXTERNAL_MODULES` (the dialogs harness defines it); the
user32 fixture is unchanged. The last recorded green run of this suite is
`docs/validation/t23-win32-hang-shutdown-2026-10-25.md` (23 tests), before
img18.

### 2.5 Codex review findings (one P1, three P2), fixed

- P1: `combo_create`'s creation measures run the owner's `WM_MEASUREITEM`,
  which may destroy the combo or its parent; `u32_control_proc` then read
  the freed control. It now revalidates the handle after `combo_create`
  (as after `measure_fixed`) and fails the creation. Regression
  (`dialogs.inc` `test_lists`): a handler destroying its window during
  both creation paths; the reviewed code dies with an ASan SEGV at
  `controls.c:2939`.
- P2: a 32-bit FNV-1a cannot establish record equality (the review
  reproduced two titles colliding for one window). `u32_sync_window` now
  keeps the last sent `w32r_window` fields and title per window and
  compares bytes. Regression (`idle_test.inc` `test_record_collision`): a
  birthday search over "Document " + 10 characters finds a colliding
  pair for the window's actual record; both title changes must send
  `W32R_WINDOW_SET`, an unchanged title must not; the hash version fails
  at line 448.
- P2: `DDL_EXCLUSIVE | DDL_READWRITE` (0) listed nothing under the
  requested-attribute rule. Decision revised to Wine's equality test
  (`LISTBOX_Directory`: the file's read-only/hidden/system/archive bits
  must equal the requested ones): `DDL_EXCLUSIVE` alone lists the plain
  read/write files, `DDL_DIRECTORY | DDL_EXCLUSIVE` the directories plus
  any file with all four bits clear (FAT files written by Windows carry
  the archive bit, so the Choose Folder list stays directories-only in
  practice). The harness marks a `.RW` file as attribute-free; regression
  `upper.inc:1090`.
- P2: `LB_DIR`/`CB_DIR` return the last item's index as it stands after
  later insertions moved it (Wine `maxinsert`). The harness enumerates in
  byte order whatever the locale; regression `upper.inc:1110` (`B.TXT`
  before `a.TXT`).

## 3. What was not changed, and why

- `InvalidateRect`'s one kernel entry per call and `PeekMessage`'s four to
  five: measurable on the host only as counts; the trial logs show no slow
  USER syscall, and the compositor numbers (section 1.1) leave no room for
  them in a lag of hundreds of milliseconds. Candidates for a later
  coalescing pass, not for a blind change.
- The 17 ms pacing itself stays (IPC volume while drawing continues); the
  desktop's own pacing is the frame clock.
- The desktop stalls of section 1.4 (desktop main loop without a frame
  for 0.5-1.1 s under disk saturation): a different process and class;
  recorded for the next trial.
- InstallShield's `load check=missing-export:GetClassName|GetTextExtentPoint|
  LoadString|GetModuleHandle|GetWindowLong` records are its own
  `GetProcAddress` probes for unsuffixed names, which Windows 9x user32/
  gdi32/kernel32 do not export either; harmless.

## 4. Host suites

- `tests.host.win32.user32.test_user32 -k production_user32`: OK (30 s),
  with `TRACE fx-claude-w32ui paced damage published before the message
  wait and an empty PeekMessage` and `TRACE fx-claude-w32ui placement
  directory traffic: move/resize 0 W32R_WINDOW_SET, hide 1, show 1`.
- `tests.host.win32.dialogs.test_dialogs`: 20 tests OK (62 s) after the
  link fix; `-k list_combo -k upper_user` OK.
- Old-code failures recorded: `idle_test.inc:369`, `idle_test.inc:399`
  (hash check disabled), `dialogs.inc:815`, `upper.inc:1055`.
- `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest discover
  -s tests/host/win32 -t .`: 513 tests OK, 76 skipped, 1888 s before the
  review fixes; after them 513 tests OK, 76 skipped, 1902 s. No QEMU, image build or
  runner-lock test was run.

## 5. What the next trial must show

1. Half-Life installer, "Scelta della cartella di destinazione", Browse:
   the directory list shows `[..]` and directories only with folder icons
   on 16 px rows; the drive combo shows `[-c-]`, `[-d-]` with disk icons,
   the current drive selected, and drops down with the same rows;
   choosing `C:\Giochi\Half-Life` (new directory) continues the install.
   Records: `[desktop] window ... title=Scelta_cartella`, `[user32] create
   ... class=ListBox|ComboBox`, no `[win32] load check=missing-export`
   other than InstallShield's probes, and `[win32] demand ... symbol=
   GetDriveTypeA ok=1`.
2. A dialog page appears complete at once (no control appearing only
   when the pointer moves). Record: between a `[desktop] window ...
   state=shown` and the next input, no `[desktop] stall` with
   `input_pending=0`.
3. Dragging a Win32 window during an installer's file copy: the window
   follows the pointer. Records: `[win32] activity` of the dragged
   process shows no `IPCReceive ... peer=6:w32srv` as the longest wait
   while dragging; `[desktop] accel ... copies=` grows with the drag.
4. The open class of section 1.4: `[desktop] stall stage=ipc ...
   input_pending=1` and `[storage] vfs_hold ... task=desktop#` during a
   file copy; if present, the desktop main loop's VFS use under disk
   saturation is the next directive.
