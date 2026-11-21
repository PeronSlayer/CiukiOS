# Area self-test (fx-area-selftest)

- **Directive:** [`docs/directives/fx-area-selftest.md`](../directives/fx-area-selftest.md), part of
  [`fx-areas.md`](../directives/fx-areas.md) (owner 2026-11-19). Written 2026-11-19.
- **Purpose:** the automated runtime proof of every row of the
  [feature inventory](os-feature-inventory.md): a run the lead starts over SSH on the trial machine
  that uses each area the way a user does and writes one report with a status per inventory row.
  The T-boot [self-test](self-test.md) stays the proof of the paths that need a reboot (display
  mode transactions before the desktop, APM/ACPI discovery, the boot itself); this run reads its
  `SELFTEST.LOG` for those rows.
- **Code:** `apps/areatest/model.[ch]` (manifest, rows, report, request, log slices; shared),
  `apps/areatest/areatest_main.c` (`/Programs/areatest`, the driver), `apps/desktop/areatest_desk.c`
  (request watcher, the driver's client class, the AREATEST queries), `apps/desktop/shell.c`
  (`desk_shell_areatest_menu/key/standby`), `apps/sshd/shell/areatest.c` (`ciuki-areatest`),
  `config/area-selftest.lst` (the manifest), `src/probes/dos/area_dos.asm` (`AREADOS.COM`),
  `src/probes/areatest/browser.html` (`BROWSER.HTM`, the local page of `browser.local_page`, fx-gap61 NW-8),
  `scripts/test/area_selftest.py` (host tool), `tests/host/test_area_selftest.py`; fx-areashots:
  `apps/areatest/shots.[ch]` (screenshot request/ack grammar, BMP writer; shared by the driver and
  `ciuki-screenshot`), `apps/sshd/shell/screenshot.c` (the one panel capture) and `areatest.c`
  (the shot server), `tests/host/areatest/shots_test.c`, `tests/host/desktop/areatest_shots_test.h`.
  fx-areafix1: `apps/desktop/caret_damage.h` (caret blinks apart from repaints, `tests/host/areatest/caret_test.c`)
  and the Start menu census rule `at_menu_census_row` (`model.c`), which `tests/host/desktop/test_iconaudit.py`
  also applies to the seeded Start menu through the production census.

## 1. Lead procedure

```
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@<ip> 'ciuki-areatest run'            # every check
ssh ... 'ciuki-areatest run only=cp.,acc.calc'                                        # a subset (id prefixes)
ssh ... 'ciuki-areatest run standby'                                                  # include Stand by: wake the machine by hand
scp -i ... CiukiUser@<ip>:/Documents/SelfTest/AREAREPORT.TXT .
python3 scripts/test/area_selftest.py summary AREAREPORT.TXT [--selftest SELFTEST.LOG]
scp -r -i ... CiukiUser@<ip>:/Documents/SelfTest/shots shots            # the screenshots (section 7)
python3 scripts/test/area_selftest.py shots-index shots --report AREAREPORT.TXT      # shots/index.html
```

`run` = `start` (write the request) + `wait` (follow `AREATEST.LOG` until its `SUMMARY`, at most
30 minutes, and take the driver's screenshots meanwhile) + `report` (evaluate and write
`AREAREPORT.TXT`). Each step can be called alone; a run started with `start` and followed from a
separate session by `ciuki-areatest shots` gets its pictures too, and `wait` and `shots` follow the
run the last `start` requested (an older complete report does not end them);
`status` prints the driver's last line. Nobody may use the machine during a run: the driver opens
and closes windows, moves one window and presses the volume and brightness keys (each change is
undone). The machine needs `ssh=1` in `C:\SYSTEM\SETTINGS\trial.cfg` (the same switch that starts
the SSH service) and a logged-on desktop. No reboot is needed; the T-boot rows come from the last
`SELFTEST.LOG` on the disk (start a `T` boot first when they must be fresh).

### 1.1 Stand by (`hw.standby`)

A run without the word `standby` skips `hw.standby` (`SKIP reason=standby_not_requested`): Stand by
cuts the network, and nothing in CiukiOS can wake the machine at a set time (6), so the request must
say that a person is at the machine.

1. Someone stays at the machine for the whole check.
2. `ssh ... 'ciuki-areatest start only=hw.standby standby'` (or `run standby` for every check;
   `start` returns at once, `run` also waits and reports). The request line carries `standby=1` and
   the desktop passes `--standby=1` to `/Programs/areatest`.
3. When the driver reaches `hw.standby` its status line reads `hw.standby (standby)`; it counts the
   ready USB and sound devices, then asks the desktop for the Shut Down dialog's Stand by
   (AREATEST STANDBY). The screen goes dark; the SSH session may drop with the network.
4. Within the check's bound (180 s from its start) the person wakes the machine: a key, the power
   button or opening the lid (APM resume events; RK Ch. 30 "Overview of Power Management",
   `wrkc30_4.htm`: wake events are device input or a software timer).
5. After the resume the driver waits 5 s and counts the devices again. `PASS` with figures
   `resume_ms usb_before usb_after sound_before sound_after`; `FAIL no_resume` when no resume was
   counted within the bound, `usb_lost`/`audio_lost` when fewer devices are ready; `SKIP
   cannot_stand_by` when the desktop reports that the machine cannot stand by.
6. Reconnect, then `ssh ... 'ciuki-areatest wait'` and `ciuki-areatest report` (or let `run`
   finish) and copy `AREAREPORT.TXT` as in 1.

## 2. Why a request file

The SSH shell and everything it starts run under the administrator's **sessionless** remote
credential (`CIUKI_SECURITY_SPAWN_REMOTE`, [ciukios-update.md](ciukios-update.md) D2). The kernel
connects only processes of the console session to that session's desktop
(`src/kernel/proc/win32/service.c` `reconnect_desktop`: the caller's `session_id` names the
desktop), so a remote command can neither open windows nor ask the desktop to start programs.
That boundary is deliberate and is not widened here. Instead:

1. `ciuki-areatest start` writes `/System/Settings/areatest.req`
   (`areatest-request format=1 id=<hex8> time=<unix> only=<prefixes> standby=0|1`).
   `/System/Settings` is PROGRAM class (`src/kernel/fs/security_policy.c`): administrators and SYSTEM
   write it, every account reads it, so a standard account cannot forge a request.
2. The desktop reads `trial.cfg` once at start. Only with `ssh=1` (`at_trial_ssh_enabled`, the rule
   of `system_ssh_parse`) it looks at the request file every two seconds (one `stat`; the file is
   read only when its time or size changed). A request is honoured once per id and only when it is
   at most ten minutes old (`at_request_should_launch`). On any other machine nothing is polled.
3. The desktop starts `/Programs/areatest --request=<id> --time=<unix> --only=<csv|-> --standby=<0|1>`
   (`desk_areatest_start`, the vector launcher: the single-argument launcher drops a word for a program
   that takes neither a file nor a page, which is how the first trial run saw "No self-test request")
   and the program reads the request from that argv, never from a settings file (atfix). The desktop
   marks that one client `selftest` (`desk_areatest_claim` in `launch_bind`). A copy of the program
   started any other way has no privilege and exits ("No self-test request for this run").
4. A `selftest` client has Task Manager's requests (window list, End Task, Switch To), may launch
   catalogue programs with arguments (an argument with spaces becomes several, as a shortcut's
   command line) or open an absolute path through the shell (`shell-open`, the ShellExecute path of
   a double-click in Files), and may send the AREATEST queries (protocol.h 120/121: STATS, MENU,
   FRAMES, WINDOW, KEY, STANDBY, INPUT). None of these exceed what the logged-on user can already
   do with Task Manager, the Start menu, Files and the keyboard; INPUT takes keys only and reaches
   the desktop's input dispatcher, never the kernel's trusted secure-attention path.

## 3. What the driver does per check kind

The driver runs the checks in manifest order, one at a time. Before each it rewrites
`/Documents/SelfTest/AREATEST.LOG` with a trailing `RUNNING <check>` line and writes
`[areatest] begin <check> run=<run>` to the kernel log; after it `[areatest] end ...`
(and `[areatest] pid <check> <pid>` once the program's window is found). A check that takes longer
than its bound fails with `deadline_exceeded=1` (as the T-boot model).

| Kind | User action reproduced | PASS when |
| --- | --- | --- |
| `program` | Start menu / Control Panel: LAUNCH `<program> [arg]` | a new window of the launched process, or of a process it started (fx-areafix1: Control Panel > Modems runs `telephon.exe` as its child, as Windows 98 runs an applet in rundll32; figure `window_pid`), appears; it draws its first frame, answers the desktop (not flagged "not responding" three polls running, and its latest PING waited less than 1 s) and then draws nothing but its caret for 700 ms (its data is loaded and painted; see 6); End Task closes the window within 8 s and the process ends within 3 s more (Windows 98: resources are freed when the program ends, RK Ch. 25 "Technical Notes", `wrkc25_5.htm`). Figures `launch_ms open_ms first_frame_ms frames settled_ms close_ms exit_ms`. An existing window reused by a single-instance program counts as opened (`reused=1`) and is left open |
| `menu` | opening every Start menu folder | every menu reachable from Start through SUBMENU entries is built exactly as the user opens it (a private copy; the open menus are untouched) and every entry's icon is resolved as the menu draws it (`shell.c menu_item_icon`, one function for both), at 16 and 32 px. The pass repeats (at most four, 1.5 s apart) until two passes agree, because a shortcut's own icon is extracted by the icon worker after the menu first asks for it. FAIL when two entries that launch different things show the same picture (FNV-1a of the pixels; a size without a picture is never equal) or a launchable entry has none. Windows 98 exceptions (`model.h at_menu_census_row`): folders share the folder icon; the Documents menu and documents or Internet shortcuts in Start menu folders (row class `document`) show their type's icon; an executable without an icon of its own shows the default program icon (class `generic`, counted apart); the bundled DOS games share the MS-DOS game icon and identity entries the Ciuki portrait; the same entry or program reached twice counts once. Every row goes to `/Documents/SelfTest/AREAMENU.TXT` (verdict, label, icon, hashes, class, the entry it repeats or duplicates). Figures `menus entries distinct_icons duplicates missing_icons generic_icons passes [icons_stable=0] same_icon=<a=b,...> no_icon=<...>` |
| `frames` | dragging a window | the program is opened and settled, then the desktop's frame-test script (`selftest_frames.c`, fx-selftest2) draws four full-screen frames and drags the topmost window up to 16 steps and back; thresholds of [fx-selftest2](../validation/fx-selftest2.md): a drag frame within 16,667 us, a full frame under 393 ms. The answer travels in the compact form of `model.h at_frames_compact` (`complete=` first; fx-areafix1: the 181-byte script line lost `complete=1` in the 160-byte payload); a line without `complete=` fails `answer_incomplete` |
| `scroll` | scrolling a window | the driver's own window scrolls 16 times through `du_scroll` (ScrollWindowEx), whose `DESK_SCROLL` hint the desktop turns into a screen copy; per-frame composite+present time from the compositor's cumulative counters (AREATEST STATS), engine copies and CPU bytes; FAIL above 16,667 us a frame |
| `gl` | an OpenGL benchmark | the program measures for a fixed time and exits by itself (a window that closes is its normal end, not `window_closed_itself`); End Task after the bound fails `did_not_finish`. `gfx.gl_fullscreen`: `gfxdemo --benchmark 5 --fullscreen` (bundled, authored) holds its native present lease (mode change); predicates: the lease grant (`[display] present_lease=grant pid=<pid> ... result=0`), its first presented frame (`[display] present_lease=first-frame pid=<pid>`) and the benchmark's verdict (`[gfxdemo] benchmark seconds=5 ... status=ok`). `gfx.gl_window`: `gfxdemo --benchmark 3` in its window on the hardware path (fx-glwindow, [GPU window regions](gl-window-regions.md)): the kernel's first windowed swap into the window region (`[display] drawable=first-frame pid=<pid>`) and `[gfxdemo] benchmark seconds=3 ... status=ok backend=hardware ... present=gpu-window`; a `[gfxdemo] gpu_window=fallback` (the scene returned to RAM composition) fails it. No mouse-route predicate: gfxdemo is native and never captures the mouse, and the kernel routes the mouse only to a Win32 holder that captured it (fx-areafix1, 6) |
| `win32` | double-clicking a program in Files | `shell-open` of the authored fixture (`/System/Win32/Fixtures/*.exe`, `/WINDOWS/CDPLAYER.EXE`, `/WINDOWS/DIALER.EXE`); a fixture ends by itself and is waited for; a fixture that is a console program may end without opening a window (`window=none`), its log predicates on the launched process id decide (fx-areafix1: `wabclient.exe` and `w32core.exe`). Other programs (CD Player, Phone Dialer) are settled and closed like `program` (End Task, then the process must end). `ddraw-exercise.exe` sets 640x480 in 8, 16 and 32 bpp exclusive full screen and loses/restores its surfaces ten times, holding the mouse with `SetCapture` after each mode set as a game does (fx-areafix1); predicates: the lease grant, the armed mouse route (`[input] lease route=armed holder=<pid>`), no `[win32] exit ... reason=crash`, no refused lease. Bound 90 s: on hardware the fixture then waits 30 s for the QEMU observer's release (`src/probes/win32_core/fixture.h` `fixture_finish`) and exits with code 1, so its exit code is not a verdict there. `w32core.exe` (fx-gap61 G1, `scripts/win32/w32core_fixture.py`) is a console program that runs the KERNEL32/ADVAPI32 checks of the Win32 core (console buffers, NLS, comm, time zone, SetLocaleInfo, computer name, toolhelp heaps, CryptoAPI, SERIALUI, change notifications, mailslots) and exits with a bitmask of its failed checks (bit n = the n-th check in run order, `w32.console_buffers` = bit 0 ... `w32.mailslot` = bit 11; fx-areafix1: the console lines are not in BOOT.LOG, the exit record is), so check `w32.core` requires `[win32] exit pid=<pid> code=00000000 reason=normal` |
| `dos` | double-clicking a DOS program | `shell-open` of `/System/AreaTest/AREADOS.COM`: mode 13h, 60 frames on the vertical retrace, then eight silent 2048-byte single-cycle Sound Blaster DMA blocks at 11025 Hz, each ended by the DSP IRQ (speaker off). Predicates: `[vm-audio] vm=* play_dma=` and `[vm-audio] vm=* cadence blocks=` (the VM's DSP and IRQ cadence records) and no `[dosvm] create refused`. A DOS window shows a running program, which draws all the time: it is settled once it has drawn its first frame and answered the desktop for 700 ms (fx-areafix1). The window closes by itself or is ended at the prompt |
| `installer` | installing and removing a program | `program` is the setup, `arg` the uninstaller it registers (its folder is the installation). The setup opens by `shell-open` (a double-click: RK Ch. 25 "Using Add/Remove Programs with Win32-based Applications", `wrkc25_2.htm`) and settles; every page is answered with Enter, its default button, and only while the window holds the focus (keys go to the focused window: otherwise Task Manager's Switch To once, then no key and `*_not_focused`): Next on Components (the title must change within 15 s), Install on Installation Folder, then Enter again only on a settled window (Close, if the setup does not close by itself) until the window and the process are gone (60 s). The folder must then hold the uninstaller and at least one more file. The uninstaller opens by `shell-open` of `arg`; its window is the first new window whose title starts with the setup's product name (the text before " Setup": NSIS runs a copy, `Au_.exe`, in another process); Enter on Confirmation (Uninstall), Enter on Completed (Close); the folder must be gone within 3 s. A folder that exists before the run is never touched (`SKIP fixture_preinstalled`). Predicate: the setup ends with `[win32] exit pid=<pid> code=00000000 reason=normal`. Figures `launch_ms open_ms first_frame_ms settled_ms page_ms install_ms installed_files uninstall_open_ms uninstall_ms [left_files]`; reasons `install_page_stuck install_window_gone install_not_focused install_not_finished install_incomplete uninstall_launch_refused uninstall_no_window uninstall_window_gone uninstall_not_settled uninstall_not_responding uninstall_not_focused uninstall_page_stuck uninstall_not_finished uninstall_incomplete` |
| `keys` | the volume and brightness keys | each key goes through the desktop's own consumer-key handler (`desk_shell_consumer`, the path of a USB or ThinkPad key): Volume Up then Down (volume back), Mute twice, Brightness Down then Up (or Up then Down at the lowest level). SKIP without a mixer and a settable backlight |
| `standby` | Stand by in the Shut Down dialog | only with `standby` in the request (procedure in 1.1): the dialog's own Stand by (`want_standby = 1`), the resume counted by `ciuki_power_events`, then 5 s for the devices; FAIL when fewer USB devices or sound devices are ready than before. The machine must be woken by hand: no timed wake exists (6). Without `standby` the check reports `SKIP reason=standby_not_requested` |
| `input` | a keyboard shortcut | `arg` holds key chords as the desktop receives them (PC/AT set 1, 0x100 for E0-prefixed keys: `347+18` is Win+E); each key is pressed and released through the desktop's own input entry (`desk_input`, AREATEST INPUT, keys only; the kernel's trusted Ctrl+Alt+Del path is not reachable this way); then the window of `program` must open, settle and close as for `program`. The tool for the area lanes' shortcut rows |
| `files` | a user changing folders in Files (FM-39, filesperf4) | `arg=/<parent>/<child>` (the manifest uses `/WINDOWS/SYSTEM`, the 1,103-entry folder of the filesperf twin). Files opens on the parent (`launch files <parent>`, settled); the child is entered as a user does, by typing its name in the focused list (type-ahead, key codes from the name) and Enter: a folder not visited by this window, read cold; Alt+Up goes to the parent (a folder the window kept: the folder-cache path) and Alt+Left (Back) returns to the child (kept: the second, cached visit). After each step the window title (`Files - <folder>`) must name the folder (`no_navigation` / `wrong_folder` otherwise, with figure `title=` of the title seen; `not_responding` with `ping_wait_ms` when Files' loop was blocked) and the window must settle. A reused window is not driven (`SKIP files_window_reused`). Figures `launch_ms open_ms folder enter_ms up_ms back_ms close_ms exit_ms` (key-to-title time as polled, about 25 ms coarse). The timing is the log predicates' job: Files writes one `[files] folder pid=<pid> rows=<n> cached=<0\|1> loading_shown=<0\|1> click_to_rows_us=<us>` line per change (click to rows ready), and the check passes only with a cold line, a cached line without a Loading state, no cold line above 100,000 us (`{>100000}`, the cold-folder target) and no cached line above 16,700 us (one 60 Hz frame). These are the filesperf targets, not figures measured on the T23: a miss is the finding. Type-ahead needs the list focused (Files focuses it on opening) and a layout whose letters match the codes (every layout of the image) |
| `kernel` | none | the result of the named T-boot check in `C:\SYSTEM\LOGS\SELFTEST.LOG`; `KERNEL` (unresolved) when that log is absent |

## 4. Manifest

`config/area-selftest.lst` is staged as `/System/AreaTest/AREATEST.LST` and read by the driver and
`ciuki-areatest`. Lines:

```
format 1
area <0-8> <key> "<name>"
check <id> kind=<kind> area=<0-8> bound=<ms> [program=<name|/path>] [arg="..."] [kernel=<id>]
      [expect="<log text>"]... [reject="<log text>"]... rows=<ID,...>
row <ID> area=<0-8> [gap=<reason>]
```

Areas: 0 core (boot, sessions and the other rows outside the eight lanes), then the eight areas of
`fx-areas.md`. Every row of sections 1-29 and the external-format gaps of the inventory appears
exactly once, in inventory order (`area_selftest.py check-manifest`, host test). A row without a
check carries `gap=` and is reported `UNCHECKED`. Predicates are substrings of BOOT.LOG lines with
`*` matching any bytes, `%PID%` the check's process id and (filesperf4) `{<=N}`, `{>=N}`, `{<N}`, `{>N}` matching a run of decimal digits whose value satisfies the bound (a number must be present; more than 18 digits never match; a `{` that is not a bound is a literal), at most three of each, 95 bytes. The bound predicates are how a timing that a program writes to the log (Files' `click_to_rows_us`) becomes a pass/fail figure.
**Area lanes add their checks here** (fx-areas.md rule 3) and remove the row's `gap=`; the host
test then requires the new rows to exist and the C and Python parsers to agree.

## 5. Reports

`AREATEST.LOG` (the driver) and `AREAREPORT.TXT` (`ciuki-areatest report`) share the grammar of
`model.c`:

```
CiukiOS area self-test format=1 run=<hex8> request=<hex8> build=<uname release> started=<unix>
EVALUATED driver_complete=1 log_slices=<n> kernel_checks=<n> shots=<n>  (AREAREPORT only)
CHECK PASS|FAIL|SKIP|KERNEL|PENDING <id> kind=<k> area=<a> ms=<n> pid=<n> rows=<ID,...> [reason=<r>] <figures>
SHOT <check id> <file>.bmp                                             (one per picture, after the CHECK lines)
RUNNING <id>                                                           (AREATEST.LOG while running)
ROW PASS|FAIL|SKIP|KERNEL|UNCHECKED <ID> area=<a> checks=<id,...> [gap=<reason>]
SUMMARY checks= passed= failed= skipped= unchecked= kernel= rows= rows_pass= rows_fail= rows_skip= rows_unchecked= rows_kernel= ms=
```

Row status: FAIL if any of its checks failed; UNCHECKED without a check or when one never ran;
KERNEL while a T-boot check is unresolved; PASS when at least one check passed and the others
passed or skipped; SKIP when all skipped. `report` turns a driver PASS into FAIL when a predicate
is not met in the check's BOOT.LOG slice (`log_expect_missing`, `log_reject_seen`,
`log_marks_missing`). Figures use the T-boot value alphabet. `done (runtime)` in the inventory is
still set by the lead from this evidence, for the image SHA-256 it ran on (AGENTS.md, Testing).

fx-deskopen: every check that opens a window (program, input, files, win32, dos, installer) also
reads the desktop's `[desktop] first-show pid=<pid> ...` record of its window and every
`[desktop] animate ...` record in its slice, without manifest predicates (`model.c`
`slice_windows`). Figures: `show_ms` (click to the complete window on the screen), `partial`
(frames that showed it before that), `zoom` and `zoom_to_show_ms`, `anim`, `anim_fps` (lowest),
`anim_frame_max_us` (highest). The check fails with `partial_frame` (not its 3 s placeholder),
`zoom_over_window` (an opening zoom over a window already shown), `anim_fps_low` (< 50) or
`anim_frame_slow` (a frame of 20 ms or more). `show_ms` against the ~250 ms target is a figure
only. Design: `window-animations.md` section 9.

## 6. Limits and decisions recorded

- **Timed wake from Stand by** is not implemented (APM 1.2 function 5311h "Get/Set/Disable Resume
  Timer", ACPI RTC alarm with `_PRW`/fixed RTC wake; Windows 98's OnNow lets software wake the
  machine at a set time, RK Ch. 30 "Overview of Power Management", `wrkc30_4.htm`). Until a kernel
  lane adds one, `hw.standby` runs only with `standby` and a person pressing a key.
- **Install and uninstall** (fx-areafix1): the setup's and the uninstaller's own pages are driven
  with Enter (section 3). Add/Remove's Install accepts only `setup.exe`/`install.exe`/`.bat` on
  removable media (`desktop.c` `install_program`), so the setup is opened as a double-click opens it.
  The removal runs the registered uninstaller rather than Add/Remove's Remove: the driver cannot read
  which entry Add/Remove has selected (the selection is drawn inside the Control Panel window and
  the `[control] programs select` record is in the machine log, which only administrators read), and
  a type-ahead that landed on another entry would remove another program. Add/Remove's Remove of the
  same fixture is proved by the QEMU acceptance case `acc-t23` (guarded by that record).
- **Mouse route of a full-screen program** (fx-areafix1): the desktop arms the kernel's mouse route
  (`proc/lease_input.c`) only for the Win32 holder of the present lease whose window holds the
  pointer capture (SetCapture, or DirectInput's exclusive mouse: `sdk/win32/user32/input.c`
  `pointer_request`; `apps/desktop/input.c` `lease_route_why`), as Windows 98 hands mouse input to
  the program that holds it. upd12i's `[desktop] lease ... route=no-pointer-window` for both
  full-screen checks was the absence of a capture, not a defect: the predicate now belongs to the
  DirectDraw fixture, which captures the mouse.
- **Settle criterion** ("loads its data within a bound"): 700 ms without a frame after the first
  frame, while the program answers the desktop's PINGs. A program that animates forever (clock,
  Media Player playing) never settles and fails `not_settled`; such programs need a check with
  their own criterion in their area lane. fx-areafix1: (1) a caret blink is not a frame. Windows 98
  blinks the caret on a system timer (`SetCaretBlinkTime`, default 530 ms) without repainting the
  window; CiukiOS programs blink it themselves, so the desktop classifies each DAMAGE
  (`caret_damage.h`: at most 32x64 surface pixels, the same rectangle as the previous small damage,
  at least 200 ms later) and AREATEST WINDOW reports the time since the last frame that was not a
  blink. Anything else, a small spinner faster than 200 ms included, is a repaint. The trial's
  CiukNote, WordPad, Terminal, CiukIDE and Run > Terminal drew 28-38 frames in 15-20 s, exactly
  one per 530 ms after the first frame: caret only. (2) The latest PING must have waited less than
  1 s (the desktop pings every second after a PONG): a program blocked in its loop draws nothing
  and looked settled (the trial's Files drew nothing while its PING went unanswered for 15 s).
  Windows' `WaitForInputIdle` likewise waits until the program waits for input with nothing
  pending. (3) Win32 (v3) windows' later frames are counted too; before, only their first frame
  was. (4) A DOS window settles as in the `dos` row.
- **Desktop-launched program output** (`gfxdemo`'s benchmark line) reaches the kernel log through
  the inherited console descriptors as `[console] [gfxdemo] benchmark ...` (upd12i): the GL checks
  use it as the benchmark's verdict (fx-areafix1).

## 7. Screenshots (fx-areashots, owner 2026-11-20)

The run checks function and timing; the owner also wants to *see* every window. After each run the lead
reviews one picture per window and per Start menu level (`shots-index`, below).

**Why two programs.** The panel capture is `DISPLAY_GET_CAPTURE` (`ciuki_devctl`), allowed only to the SSH
service lineage (`file_dispatch`, `security_sshd_lineage`; that kernel check is not widened).
`/Programs/areatest` is started by the desktop, so it cannot capture; `ciuki-areatest wait|shots` runs in the
SSH lineage for the whole run and captures for it. They talk through two small files (grammar and limits in
`apps/areatest/shots.h`):

```
/Documents/SelfTest/shot.req   areatest-shot format=1 run=<hex8> serial=<u32> time=<unix> name=<name> rect=<x,y,w,h|full>
/Documents/SelfTest/shot.ack   areatest-shot-ack format=1 serial=<u32> result=<0|-errno> file=<name>.bmp size=<w>x<h>
/Documents/SelfTest/shots/<name>.bmp   bottom-up 24-bit BMP of the rectangle
```

- **Driver** (`take_shot`): writes `shot.req` (a new serial, atomically), then, while pumping its window and
  answering the desktop, polls `shot.ack` every 100 ms for the same serial, at most `AT_SHOT_WAIT_MS` (3 s).
  A missing or failed ack never fails a check: the check's figures get `shot=none` (no answer) or
  `shot_failed=<n>` (the waiter answered with a failure), `shots=<n>` counts the pictures taken. A run with no
  waiter works: after `AT_SHOT_MISS_LIMIT` (4) unanswered requests in a row the driver stops asking (each
  later shot-taking check records `shot=none`), so the cost of a run without a waiter is about 12 s, not 3 s per
  window. Start the waiter before or with `start` (`ciuki-areatest run` does).
- **Waiter** (`serve_shot`): polls `shot.req` every `AT_SHOT_POLL_MS` (150 ms); answers each serial once;
  drops a request older than `AT_SHOT_MAX_AGE_S` (4 s: the driver gave up after 3 s and the screen has moved
  on), and one already acknowledged by another waiter. It captures with `shell_capture_panel` (the one capture
  code `ciuki-screenshot` also uses), crops to the rectangle (`at_shot_crop`: clamped to the screen, a drop
  shadow past an edge is cut; `full` or an empty rectangle is the whole screen), writes the BMP through
  `at_bmp_write` (the one BMP writer, also used by `ciuki-screenshot`) and then the ack. `start` clears the
  previous run's `shots/*.bmp`, `shot.req` and `shot.ack`. **Withdrawal (fx-areafix2).** Whole-second ages
  are too coarse: trial upd12j filed the screen after Add/Remove Programs had closed as
  `cp.programs-control.bmp` (`shot=none`, the waiter wrote it during the next check). The driver removes
  `shot.req` when it stops waiting, and the waiter keeps the BMP and acknowledges only when, after the
  capture, `shot.req` still holds the request it served (`at_shot_request_current`: serial, run and name);
  otherwise it deletes the picture.
- **What is photographed.** A window check: after the window has settled (it drew and has not drawn for
  700 ms) and its figures were taken, before End Task: `program`, `control` panels, `dos` and `installer`
  windows (a window that closed itself or is not there is not photographed), `frames` after the frame script,
  `input` after its settle and `files` after the three folder changes. The rectangle is the window's frame
  with its drop shadow (`desk_outer`), which `DESK_AT_WINDOW` now carries in four more words (x, y, w, h,
  bytes 20-35; fx-areafix1's quiet time, caret blinks and PING wait follow as bytes 36-47; fx-areafix2's count of
  unrelated windows above it that overlap it, the topmost one's window id and process as bytes 48-59, 60 in all).
  **Overlap (fx-areafix2).** At the screenshot a window check fails with `overlapped` (figures `overlapped=<n>
  over_window=<id> over_pid=<pid>`) when windows of another process, not in the checked window's owner chain,
  are shown above it and overlap it: a newly started program's window is activated and comes on top, as on
  Windows 98 (trial upd12j's AutoPlay prompt covered every window opened after it). A GL or Win32 fixture ends by itself and a full-screen game owns the panel: they
  are not photographed. A Start menu check (`menu`): after the census, one whole-screen picture per menu
  level, the menu opened by the desktop exactly as a user opens it (`DESK_AT_MENU_SHOW`).
- **`DESK_AT_MENU_SHOW` (= 8, the next AREATEST operation after INPUT = 7).** `a` = depth 0..4 in the low
  byte (0 is the Start menu alone) and the menu kind the last level must be above it (`a >> 8`); `b`, `c` =
  the SUBMENU entry index of each level, 16 bits each (levels 0, 1 in `b`; 2, 3 in `c`); `a = 0xff` closes
  the menu. The desktop opens the real Start menu (`desk_menu_open`) and walks the chain with the shell's own
  `submenu`, answers the number of open levels, `-ENOENT` when the live menu differs from the census,
  `-EINVAL` for a bad depth or kind, `-EBUSY` while powering down, `-EPERM` for any client but the driver.
  The driver records, while it reads the census, how each level is opened (parent and entry index); a level
  deeper than four entries is skipped (`menu_shot_skipped`). It waits 700 ms after each open (the menu's
  animation and a folder menu's scan), asks for the picture and closes the menu.
- **Names.** `<check id>-<program>` for a window (`cp.display-control`, `inst.fixture-setup`), `<check
  id>-menu-start[-<entry>...]` for a menu level, lower case, only `[a-z0-9._-]` (other bytes become one `-`),
  at most 71 characters, `-2`, `-3` for a repeat within a run (`at_shot_name`).
- **Timing is unaffected.** A shot happens after the window's own measurements; the time spent on shots is
  taken out of the check's `ms` (so `deadline_exceeded` never counts it) and reported as `shot_ms=<ms>`.
  The run is longer by the shots' own time: about 0.3-1.2 s per window (one 100 ms poll step, the waiter's
  150 ms poll, the capture and the BMP write on the FAT32 volume; a 1024x768 whole screen is 2.3 MB), plus
  0.7 s per menu level; about 90 window checks (84 `program`, DOS, installer, frames, input, files) and the
  census's menu levels (14 in the host test's desktop: Start, 5 below it, 8 below those) add roughly
  1.5-2.5 minutes to a run. These are estimates from the code's waits, not measurements: the first run on the
  T23 gives the real figure (`shot_ms` per check, the run's `ms=`).
- **Report.** The driver lists every acknowledged picture as `SHOT <check> <file>` in `AREATEST.LOG`;
  `ciuki-areatest report` copies those lines into `AREAREPORT.TXT` (and `EVALUATED ... shots=<n>`).
  `area_selftest.py summary` prints `shots: <n> pictures, <m> checks without an answer, <k> with a failed
  capture`, the unanswered check ids and every `SHOT` line; pictures never change the verdict or the exit code.
- **Contact sheet.** `area_selftest.py shots-index <dir>` (the fetched `shots` folder, or the whole `SelfTest`
  folder) writes `<dir>/index.html`: every picture grouped by area, with its check, kind and program, the
  check's status and reason, the file name and size; the BMP behind each thumbnail link. Each BMP gets a PNG
  beside it (W3C PNG, 8-bit RGB) because a browser loads a 2 MB whole-screen BMP slowly; `--no-png` skips
  them. The report names the pictures; files it does not list are matched to a check by name prefix; a listed
  picture the folder lacks is reported and exits 1.
- **Known limits.** The picture is the panel as the desktop shows it: another window on top of the program
  (the driver's own 480x196 window, a notification) is in it. The driver does not move its window out of the
  way; if reviews show it covering windows, a later step minimises it for the picture. A window the desktop
  has minimised is photographed full-screen (it has no visible rectangle).

## 8. References

- Windows 98 Resource Kit (owner's extraction, `build/rskt`): Ch. 25 "Technical Notes"
  (`wrkc25_5.htm`: Close Program, per-thread resources freed when an application ends); Ch. 27
  Table 27.1 (`wrkc27_2.htm`: Windows Report Tool, a system report gathered for support); Ch. 26
  "Tracking Performance with System Monitor" (`wrkc26_9.htm`: measuring a local or remote computer);
  Ch. 30 "Overview of Power Management" (`wrkc30_4.htm`: OnNow wake events, timed wake).
- fx-areashots: Windows 98 Resource Kit (`build/rskt`) Ch. 25 Table 25.2 (`wrkc25_3.htm`) lists PRINT SCREEN and
  ALT+PRINT SCREEN among the keys Windows reserves; the Resource Kit does not describe their capture
  scope, so the two scopes used here (the whole screen for menus, the window's rectangle for windows) follow
  the Windows convention for those keys and are this lane's decision; Microsoft Learn
  [Bitmap Storage](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage) (BITMAPFILEHEADER,
  BITMAPINFOHEADER, rows padded to a multiple of four bytes, bottom-up with a positive height) and
  [BITMAPINFOHEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapinfoheader);
  W3C [Portable Network Graphics (PNG) Specification, 2nd ed.](https://www.w3.org/TR/png/) sections 5
  (datastream, CRC), 7.2 and 11.2.2 (IHDR, IDAT) for the contact sheet's thumbnails; the SSH-lineage rule is
  the repository's own (`src/kernel/proc/syscalls_file.c`).
- Microsoft: [WM_CLOSE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-close),
  [SetCaretBlinkTime](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcaretblinktime),
  [About Carets](https://learn.microsoft.com/en-us/windows/win32/menurc/about-carets),
  [WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle),
  [ScrollWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindowex),
  [ShellExecute](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecutea),
  [WM_POWERBROADCAST](https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast).
- Wine 10.0 (the upstream of `sdk/win32`): `dlls/win32u/input.c` `display_caret`/`toggle_caret` (the
  system inverts only the caret rectangle on its blink timer, default 500 ms or the registry's
  CursorBlinkRate) and `dlls/comctl32/listview.c` `LISTVIEW_ProcessLetterKeys` (the list view's
  incremental search restarts only after `KEY_DELAY`, 450 ms, between keys; adding or removing
  items never clears it), the basis of Files keeping its type-ahead run across a refresh.
- Windows 98 Resource Kit Ch. 22 (`wrkc22_3.htm`, "Finding People on the Internet"): Start > Find >
  People searches the Address Book (Wabfind.dll); the Find menu's entries name their subject.
- Advanced Power Management BIOS Interface Specification 1.2 (Intel, Microsoft, 1996), function
  5311h; Creative Labs "Sound Blaster Series Hardware Programming Guide" (DSP 14h, 40h, D3h, E1h,
  reset 2x6h); Intel 8237A data sheet; IBM VGA Technical Reference (input status 1, 3DAh bit 3).
