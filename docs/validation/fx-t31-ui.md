# fx-t31-ui: pointer lag, animated busy cursors, Start menu activation, Start keys, boot log retention

Directive `docs/directives/fx-t31.md` item 3 (`ui`). Evidence: T23 trial of
hardware image `3ad8ec67` (build `3ac987e39`), `legacy/local/physical/3ad8ec67/LOGS/BOOT.LOG`
(read in place, private). Host tests only; QEMU and hardware evidence is for
the lead (end of this record).

## 1. Pointer lag in Files and during installations

### What the log shows

- Desktop stalls with the hardware pointer (`pointer=hw`, lines 326, 482):
  `stall stage=render ... no_frame_ms=597` and `1101` (lines 799, 801) when
  the Quake III setup's first window appeared (`first-frame ... window_ms=4010
  paint_ms=1930`, line 803), then render/shell/ipc stalls of 0.5–1.8 s around
  Half-Life (lines 1542–2726).
- The storage writer during the setup's file copy: `[storage] writer_busy
  passes=852 kicks=1558309 window_ms=2000` (line 1003; 450,182, 1,313,445 and
  1,241,007 at lines 999, 1076, 1122).
- `[kernel] stretch_max_ms=1788 task=storage-writer#15 eip=c01c4ba5
  resched_lat_max_ms=1786` (line 1388) with `[cpu] top=storage-#15:564k564s1788`
  (line 1386); the stretch EIP resolves in the img31 `VMM.ELF` to `wait_wake`
  (`src/kernel/core/sync.c:618`), the wait-queue walk a cache kick performs.
  The kernel is not preemptible (`core/task.c`): for 1.8 s no task, the
  desktop included, could run.

### Causes

1. **Kick storm in the block cache.** `cache_writeback_tick` rescheduled the
   writer once per dirty block of its scan (`schedule_writeback` per block,
   each due "now" while the device was over its dirty budget), and every
   `kick_writer` woke the writer's wait queue (`kwait_wake_all`: interrupts
   off over the waiter list). With thousands of dirty blocks per pass that is
   ~750,000 wakes a second on the P_DEVICE writer, i.e. the 1.8 s stretch.
   Every other cache publisher (writes over the budget, stream read-ahead) had
   the same per-call wake.
2. **The hardware pointer only moved at the end of a desktop frame.**
   `compositor.c` issued `CIUKI_ACCEL_CURSOR_MOVE` only after composing and
   presenting a complete frame, so any stall of the desktop's single
   input/compositor/shell thread (render, shell, IPC, or the kernel stretch
   above) froze the pointer.

### Sources and decisions

- Windows 3.1 DDK, display drivers, MoveCursor: "The MoveCursor function is
  called at mouse-interrupt time, outside of the main thread of Windows
  processing"; coordinates are read with interrupts disabled (EnterCrit /
  LeaveCrit) — <https://dos-help.soulsphere.org/ddag31qh.hlp/MoveCursor.html>.
- Windows 95 DDK, "Cursor Position and Appearance": "As the user moves the
  mouse, the mouse generates hardware interrupts"; VMOUSE then calls the
  cursor's MOVECURSOR — <https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2A77.HTM>.
- ReactOS `win32ss/user/ntuser/msgqueue.c`, `co_MsqInsertMouseMessage`: on a
  mouse move `GreMovePointer(hdcScreen, Msg->pt.x, Msg->pt.y)` runs in the
  raw-input path before the WM_MOUSEMOVE is posted to the application thread —
  <https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/msgqueue.c>.
- Windows' lazy writer runs on a timer, not per cache event (already the
  fx-23 rationale in `fs/cache.h`).

Decisions:

- **Cache (whole class):** `kick_writer` wakes the wait queue only for the
  first kick after the writer last began to wait (`writer_kick_pending`,
  cleared under the cache lock in `cache_writer_wait` before the writer
  re-checks `cache_writeback_due` and captures its wake ticket). A kick while
  the writer is not waiting was already consumed by that due check, so the
  semantics are unchanged; only the wake walk is gone. The write-back scan
  publishes its earliest deadline once after the scan (`schedule_writeback`
  keeps the minimum, so one call with the minimum equals one call per block).
  `[storage] writer_busy` now also reports `wakes=`.
- **Motion-time hardware pointer (RIT/MoveCursor model):** every relative
  motion bound for the desktop passes `i8042.c enqueue()` (PS/2 decoded on the
  kernel work thread, USB HID and serial mice from their paths). There the
  kernel tracker (`drivers/pointer_track_core.h`, `pointer_track.c`) applies
  it with the desktop's own arithmetic (speed numerator over 8 with per-axis
  remainders as `desk_shell_scale_motion`, screen clamp as `axis`, the pointer
  clip as `DESK_V3_CLIP`) and a P_DEVICE task `pointer` moves the cursor
  through `fbdev_cursor_track` under the presenter lock. The register writes
  are not done in the interrupt itself because a display driver's
  `cursor_move` is not interrupt-safe (Savage CR46–CR49 are CRTC index/data
  pairs, `savage2d.c cursor_move`); the Win 3.1 DDK asks the same exclusion of
  an interrupt-time MoveCursor.
- **The desktop stays the owner.** It publishes `INPUT_POINTER_TRACK`
  (`struct ciuki_pointer_track`, 60 bytes, generation checked) with its
  position, the last kernel input sequence that position includes, speed,
  remainders, hotspot and clip; the kernel replays the logged motion the
  desktop has not read yet (64-entry log; if it lost unread motion the
  desktop's position stands until the next publication). While armed, a
  desktop frame's `CURSOR_MOVE` uses the tracker's (newer) position so a
  lagging frame never pulls the pointer back. Armed only for a two-colour
  hardware cursor of the current shape; software, colour (ARGB batch),
  hidden, relative/DirectInput-style, saver, power, lease and trails disarm;
  a shape load disarms for its MOVE and the frame's end re-arms with the new
  hotspot; a secure-attention domain switch disarms.
- What blocked the render stage while Files listed the Quake III folder and
  the setup started: the same writer stretches (kick storm while the setup's
  self-extraction wrote) plus the setup's own CPU; the trial's `[cpu]` dumps
  that would name the rest were dropped by the statistics budget (item 5),
  which is raised so the next trial keeps them.

## 2. Animated busy cursors

- Win32 SDK, "Cursors" / `LoadCursor`: `IDC_WAIT` (32514) and
  `IDC_APPSTARTING` (32650) are system cursors; an animated cursor is a RIFF
  `ACON` file: `anih` header (frames, steps, display rate in 1/60 s jiffies,
  `AF_ICON`), optional `rate` and `seq ` chunks, `LIST fram` of `icon` CUR
  frames. Wine `dlls/user32/cursoricon.c`: `CURSORICON_Load` tries
  `RT_ANICURSOR` when no `RT_GROUP_CURSOR` exists and builds the cursor with
  `CURSORICON_CreateIconFromANI` (`anih`; `seq ` only with
  `ANI_FLAG_SEQUENCE`; `rate`) —
  <https://gitlab.winehq.org/wine/wine/-/blob/master/dlls/user32/cursoricon.c>.
- The ANI parser and timeline already existed (`libdeskui/cursorx`), but the
  Standard scheme's Busy and Working roles were static rasters, and any image
  cursor forced the software pointer (`pointer_capable`).

Decisions:

- `scripts/cursors/build_ciuki_ani.py` builds `assets/cursors/ciuki_busy.ani`
  and `ciuki_working.ani` from the committed Ciuki SVGs (wheel turned 45° per
  frame, 8 frames × 6 jiffies; arrow and hotspots fixed; opaque pixels with
  the `build_ciuki.py` thresholds, software shadow as translucent black);
  `ciuki_ani.h` embeds them. Icon-family rules: original CiukiOS artwork,
  GPL-2.0, no Windows artwork, the approved portrait untouched.
- The Standard scheme (no browsed file, no accessibility Large/Inverse) uses
  them for `DESK_CURSOR_BUSY` / `DESK_CURSOR_ARROW_BUSY`; other schemes and
  browsed role files are unchanged.
- The hardware cursor takes any pointer image whose frame is two-colour
  (opaque black/white, transparent, translucent black shadow dropped as for
  the static cursors) — one `CURSOR_SET` per frame, `CURSOR_MOVE` alone
  between frames; colour images stay software, or use the ARGB command
  cursor where the driver offers it. Windows' display drivers likewise take a
  monochrome pointer in hardware. Application client cursors (v3) keep their
  existing software path.
- USER `LoadCursor` loads `RT_ANICURSOR` resources (Wine order), shared, so
  an installer's animated cursor resource animates like its files already did.

## 3. Start menu over a newly activated program

- Log: `focus pid=12 window=3 ... app=Quake_3_Arena_Demo_Setup` (786) and later
  `focus pid=10 window=2 ... app=files` (830): the installer was activated
  while the Start menu (opened over Files) stayed drawn above it, and closing
  the menu restored the focus the menu had saved (Files).
- Sources: WM_CANCELMODE — "the system sends this message to the active window
  when a dialog box or message box is displayed ... DefWindowProc ... cancels
  internal menu processing" —
  <https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-cancelmode>;
  Wine `dlls/win32u/menu.c` `track_menu` leaves the menu loop on WM_CANCELMODE
  and `NtUserEndMenu` posts it to the top popup.
- Decision: an activation change (`desk_focus` to another window) dismisses
  every shell menu without restoring the saved focus (`desk_menu_dismiss`); a
  new native top-level window is activated as Win32 ones already were (it no
  longer opens under the menu with `menu_focus`). Re-activating the window
  that owns an open window menu keeps it; shell notices that do not activate
  keep the menu (unchanged `low_resources` behaviour).

## 4. Windows key and Ctrl+Esc

- Microsoft, *Windows 98 Keyboard Guide* (1998):
  "Windows logo key or CTRL+ESC — Opens the Start menu"; "When you use
  CTRL+ESC, you can press ESC again to place the keyboard focus on the Start
  button. When you use the Windows logo key, pressing ESC again closes the
  Start menu." HOME is a navigation key: "Selects the first ... item in the
  list", "Moves ... to the beginning ... of the current line" —
  <https://learn.microsoft.com/en-us/previous-versions/cc751408(v=technet.10)>.
- Both keys already toggled the Start menu (`shell.c` logo-key release and
  Ctrl+Esc, tested in `taskbar_test.c` and `v3_test.c`). Decision recorded:
  **Home is not bound** to the Start menu (it stays a navigation key, as in
  Windows 98); keyboards without a Windows key use Ctrl+Esc. Changed: after
  the Windows key, Esc closes the menu without putting the focus on the Start
  button (only Ctrl+Esc, Esc does), as the guide says.

## 5. Boot log retention and budget

- Log: `[kernel] bootlog ... rotations=1` (2548): the 2.75 MiB file's runtime
  ring wrapped once in the 37 minute boot; the file kept the 128 KiB prefix
  (to 131 s) and the last 190 s (2050–2241 s); everything between was
  overwritten. `budget_dropped_lines=2084 budget_windows=32` (3657) with
  `kinds=cpu/task:57..63` (1443, 2587, 3744): the stall dumps' per-task lines
  were cut at 8.
- The kernel already keeps the two previous boots (`BOOT1.LOG`, `BOOT2.LOG`,
  `vfs_log_rotate`), the analogue of Windows 98's `BOOTLOG.PRV`; the trial
  copy took only `BOOT.LOG`, and `scripts/capture_physical_logs.py` copied
  only the old `SYSTEM/BOOT.LOG` path.
- Decision (superseded by the review, item 8 below): the first version made
  each log 5.5 MiB; the lead kept 2.75 MiB and rate-limited the stall dumps.
  The capture script copies `SYSTEM/LOGS/BOOT.LOG`, `BOOT1.LOG`, `BOOT2.LOG`
  and `CIUKIST.LOG`. A fourth file (BOOT3) was not added: the three-name rotation
  is one locked, power-cut-tested operation (`test_powercuts`,
  `test_log_recovery`); widening it needs that matrix redone.

## 6. Start button C2 (owner-approved 2026-11-08, coordinator request)

Spec: `build/lead-scratch/start-mockup/spec-c2.md` in the main tree (with
`start-mockup-c2.png`, `preview-c2.png`). Implemented in `shell.c draw_start`
with the geometry generated by `convert_portrait.py --geometry`
(`start-orb.h`/`start-orb.json`, `button_box` [3,3,86,26]; `orb_box` kept
as an alias for runner observers): 86x26 pill inside the 32 px bar (radius
13, no well, no protrusion, no shadow), spec gradients for normal / hover /
pressed, gloss (white alpha 46, upper half, inset 2/1) in normal and hover,
1 px #121E30 border, inner line #AAC4E4@110 (pressed #0A1424@120),
medallion radius 11 at (13,13) #F0E4C8 with #121E30 outline, the approved
portrait at 18 px from the existing deterministic area scaler of
`assets/brand/ciuki-logo.png` (`desk_shell_icon("ciuki",18)`, circular
mask, not redrawn), "Start" white at x 29 vertically centred with a
[1,2,1]² blurred black shadow at (+1,+1), alpha 150. Deviation: the text
face is the UI family's Inter 13 Bold (`DESK_FONT_TITLE`); Liberation Sans
is not part of the pinned font set (`assets/fonts/upstream`).

Pressed (menu open — mouse, Windows key or Ctrl+Esc) changes only the
gradient and the inner line: `start_orb_test.c` captures the medallion
interior and the opaque text pixels in normal, hover, pressed (mouse) and
pressed (Windows key) and requires them identical. The menu now drops at
(3, 32); a menu taller than the work area still starts at the top (as
before), beside the pill. The hit test is the pill shape.

## 7. System hotkeys (coordinator request)

- Windows key alone toggles the Start menu on release only if no other key
  was pressed meanwhile (existing `logo_down`); Win down, R, Win up opens Run
  and does not toggle the menu (tested). After the Windows key, Esc closes the
  menu; after Ctrl+Esc, Esc puts the focus on the Start button (Windows 98
  Keyboard Guide).
- Ctrl+Shift+Esc opens Tasks (Task Manager) or brings a running one to the
  front, never the Start menu, from any focused program; a DOS window whose
  PIF keeps Ctrl+Esc keeps this chord; a full-screen DOS VM owns the keyboard
  (unchanged rules). This is the Windows NT/2000 shortcut — Windows 98 has no
  Ctrl+Shift+Esc; its Close Program list stays on Ctrl+Alt+Del.

## Review amendments (after commit 9463fcd62)

1. `INPUT_POINTER_TRACK` was 0x490a, already `INPUT_FORCE_CONTROL`;
   `grant_input_devctl` took the force-feedback branch and refused every
   publication (-EINVAL), so the tracker never armed and the desktop sent two
   failing calls a frame. Now 0x490b (free); `tests/host/abi_devctl_unique.py`
   (run by `host_abi_tests.sh`) fails on any duplicate devctl number in the
   kernel ABI headers; `logon_service_test.c` publishes through
   `grant_input_devctl`. The desktop stops publishing after -ENOTTY/-ENOSYS/
   -EOPNOTSUPP and does not resend a refused state every frame.
2. A stall longer than the motion log made the tracker fall back to the
   desktop's stale position (pointer snapped back, then jumped). When unread
   motion was lost and the tracker was armed for the same mode, it now keeps
   its own position (old base plus every motion) and takes only speed, clip,
   hotspot and screen; the log holds 512 axis events (~2 s at 125 Hz).
3. USB and serial motion arrives with interrupts off: the tracker wakes its
   task with `kwait_wake_irq(&changed,false)` (sync.h contract).
4. While the Start menu is open the focus is parked (-1): a closing
   background window no longer activates the next one (which dismissed the
   menu); if it was the window the menu restores, the menu restores the next.
5. Animation frames: `CIUKI_CURSOR_SET_SHOW` (rect.width flag of
   `CIUKI_ACCEL_CURSOR_SET`) replaces a visible cursor's shape and shows it in
   one locked request at the tracker's position; the desktop keeps the tracker
   armed across frame and shape changes (it publishes the new hotspot first).
6. The Start text uses the fixed `DESK_FONT_TITLE` face, never the
   Appearance title font (the pill is fixed size). Inter 13 Bold instead of
   Liberation Sans 14 is accepted by the lead.
7. `LoadCursor`/`LoadIcon` return the same shared handle for the same
   resource (module + HRSRC, as Wine's `CURSORICON_Load` finds LR_SHARED
   images), for `RT_ANICURSOR` and group resources.
8. Boot log sizing per the lead: back to 3 × 2.75 MiB; the first 8 stall
   dumps and then one a minute are kept whole (section 5 and
   `docs/design/boot-log-publication.md`); unclean-mount log recovery stops
   after a zero run longer than the protected prefix plus one batch instead of
   reading every reserved sector; the power-cut matrix is back to its
   original sizes.
9. Canonical build: `#pragma weak cfg_mouse_numerator` left an undefined weak
   symbol in LOGON (`sdk/tests/check_sdk.py` refuses those); the compositor
   now carries a weak default definition (1:1) that settings.c overrides.

## Tests (regressions fail on the code before this change)

| Test | Old code |
| --- | --- |
| `tests/host/fs/cache_writer_kick_test.c` (file-API runner group `cache-writer-kick`) | fails: wakes per kick |
| `tests/host/desktop/pointer_track_test.c` (`test_accel.test_pointer_track`) | does not build (no tracker/publication) |
| `tests/host/pointer_track_core_test.c` (`host_kernel_tests.sh`) | new module |
| `tests/host/desktop/animated_pointer_test.c` (`test_accel.test_animated_pointer`) | fails: busy frame never reloads |
| `tests/host/desktop/taskbar_test.c` `start_menu_activation` | fails: menu stays over the new window |
| `tests/host/bootlog_test.c` statistic budget / capacity | fails: 70-task dump dropped, 3 × 2.75 MiB |
| `tests/host/win32/user32/user32_test.c` RT_ANICURSOR | fails: LoadCursor returns 0 |
| `tests/host/desktop/start_orb_test.c` C2 states aligned (`test_start_orb`) | fails: orb geometry, pressed shift |
| `taskbar_test.c` Win+R, Ctrl+Shift+Esc | fails: Ctrl+Shift+Esc opened Start |

## QEMU / hardware evidence for the lead

- `[storage] writer_busy passes=... kicks=... wakes=...`: `wakes` at most
  about one per pass; no `stretch_max_ms` above ~20 for `storage-writer`
  during the Quake III setup copy.
- `[pointer] track moves=1 ...` once after logon, then every 4096 moves;
  `refused=` small, `last_error` 0 or -16 (presenter busy).
- No `[desktop] stall stage=render` while moving the pointer over Files;
  pointer visibly moves during `stall` records.
- Busy/Working pointer animates in hardware (`[desktop] accel ... pointer=hw`
  with `pointer_fallbacks=0` while the setup shows IDC_WAIT).
- `SYSTEM/LOGS/BOOT1.LOG` / `BOOT2.LOG` present; `[kernel] bootlog ...
  rotations=0` for a boot under an hour; `budget_dropped_lines` near 0.
