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
  `scripts/test/area_selftest.py` (host tool), `tests/host/test_area_selftest.py`;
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
```

`run` = `start` (write the request) + `wait` (follow `AREATEST.LOG` until its `SUMMARY`, at most
30 minutes) + `report` (evaluate and write `AREAREPORT.TXT`). Each step can be called alone;
`status` prints the driver's last line. Nobody may use the machine during a run: the driver opens
and closes windows, moves one window and presses the volume and brightness keys (each change is
undone). The machine needs `ssh=1` in `C:\SYSTEM\SETTINGS\trial.cfg` (the same switch that starts
the SSH service) and a logged-on desktop. No reboot is needed; the T-boot rows come from the last
`SELFTEST.LOG` on the disk (start a `T` boot first when they must be fresh).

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
| `program` | Start menu / Control Panel: LAUNCH `<program> [arg]` | a new window of the launched process appears; it draws its first frame, answers the desktop (not flagged "not responding" three polls running, and its latest PING waited less than 1 s) and then draws nothing but its caret for 700 ms (its data is loaded and painted; see 6); End Task closes the window within 8 s and the process ends within 3 s more (Windows 98: resources are freed when the program ends, RK Ch. 25 "Technical Notes", `wrkc25_5.htm`). Figures `launch_ms open_ms first_frame_ms frames settled_ms close_ms exit_ms`. An existing window reused by a single-instance program counts as opened (`reused=1`) and is left open |
| `menu` | opening every Start menu folder | every menu reachable from Start through SUBMENU entries is built exactly as the user opens it (a private copy; the open menus are untouched) and every entry's icon is resolved as the menu draws it (`shell.c menu_item_icon`, one function for both), at 16 and 32 px. The pass repeats (at most four, 1.5 s apart) until two passes agree, because a shortcut's own icon is extracted by the icon worker after the menu first asks for it. FAIL when two entries that launch different things show the same picture (FNV-1a of the pixels; a size without a picture is never equal) or a launchable entry has none. Windows 98 exceptions (`model.h at_menu_census_row`): folders share the folder icon; the Documents menu and documents or Internet shortcuts in Start menu folders (row class `document`) show their type's icon; an executable without an icon of its own shows the default program icon (class `generic`, counted apart); the bundled DOS games share the MS-DOS game icon and identity entries the Ciuki portrait; the same entry or program reached twice counts once. Every row goes to `/Documents/SelfTest/AREAMENU.TXT` (verdict, label, icon, hashes, class, the entry it repeats or duplicates). Figures `menus entries distinct_icons duplicates missing_icons generic_icons passes [icons_stable=0] same_icon=<a=b,...> no_icon=<...>` |
| `frames` | dragging a window | the program is opened and settled, then the desktop's frame-test script (`selftest_frames.c`, fx-selftest2) draws four full-screen frames and drags the topmost window up to 16 steps and back; thresholds of [fx-selftest2](../validation/fx-selftest2.md): a drag frame within 16,667 us, a full frame under 393 ms. The answer travels in the compact form of `model.h at_frames_compact` (`complete=` first; fx-areafix1: the 181-byte script line lost `complete=1` in the 160-byte payload); a line without `complete=` fails `answer_incomplete` |
| `scroll` | scrolling a window | the driver's own window scrolls 16 times through `du_scroll` (ScrollWindowEx), whose `DESK_SCROLL` hint the desktop turns into a screen copy; per-frame composite+present time from the compositor's cumulative counters (AREATEST STATS), engine copies and CPU bytes; FAIL above 16,667 us a frame |
| `gl` | a full-screen OpenGL program | `gfxdemo --benchmark 5 --fullscreen` (bundled, authored) opens, holds its native present lease (mode change) for its five-second measurement and exits by itself; log predicates require the lease grant (`[display] present_lease=grant pid=<pid> ... result=0`) and the armed input route (`[input] lease route=armed holder=<pid>`) |
| `win32` | double-clicking a program in Files | `shell-open` of the authored fixture (`/System/Win32/Fixtures/*.exe`, `/WINDOWS/CDPLAYER.EXE`, `/WINDOWS/DIALER.EXE`); a fixture that ends by itself is waited for, others are settled and closed. `ddraw-exercise.exe` sets 640x480 in 8, 16 and 32 bpp exclusive full screen and loses/restores its surfaces ten times; predicates as `gl` and no `[win32] exit ... reason=crash`. `w32core.exe` (fx-gap61 G1, `scripts/win32/w32core_fixture.py`) is a console program that runs the KERNEL32/ADVAPI32 checks of the Win32 core (console buffers, NLS, comm, time zone, SetLocaleInfo, computer name, toolhelp heaps, CryptoAPI, SERIALUI, change notifications, mailslots) and exits with its failure count, so check `w32.core` requires `[win32] exit pid=<pid> code=00000000 reason=normal` |
| `dos` | double-clicking a DOS program | `shell-open` of `/System/AreaTest/AREADOS.COM`: mode 13h, 60 frames on the vertical retrace, then eight silent 2048-byte single-cycle Sound Blaster DMA blocks at 11025 Hz, each ended by the DSP IRQ (speaker off). Predicates: `[vm-audio] vm=* play_dma=` and `[vm-audio] vm=* cadence blocks=` (the VM's DSP and IRQ cadence records) and no `[dosvm] create refused`. A DOS window shows a running program, which draws all the time: it is settled once it has drawn its first frame and answered the desktop for 700 ms (fx-areafix1). The window closes by itself or is ended at the prompt |
| `installer` | running a setup program | `shell-open` of the authored NSIS fixture; the installer window must open and close. Driving its pages and the uninstall through Add/Remove Programs is **not** automated yet: the check reports `SKIP reason=install_uninstall_not_driven scope=launch_only` (see 6) |
| `keys` | the volume and brightness keys | each key goes through the desktop's own consumer-key handler (`desk_shell_consumer`, the path of a USB or ThinkPad key): Volume Up then Down (volume back), Mute twice, Brightness Down then Up (or Up then Down at the lowest level). SKIP without a mixer and a settable backlight |
| `standby` | Stand by in the Shut Down dialog | only with `standby` in the request: the dialog's own Stand by (`want_standby = 1`), the resume counted by `ciuki_power_events`, then 5 s for the devices; FAIL when fewer USB devices or sound devices are ready than before. The machine must be woken by hand: no timed wake exists (6) |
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
EVALUATED driver_complete=1 log_slices=<n> kernel_checks=<n>          (AREAREPORT only)
CHECK PASS|FAIL|SKIP|KERNEL|PENDING <id> kind=<k> area=<a> ms=<n> pid=<n> rows=<ID,...> [reason=<r>] <figures>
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

## 6. Limits and decisions recorded

- **Timed wake from Stand by** is not implemented (APM 1.2 function 5311h "Get/Set/Disable Resume
  Timer", ACPI RTC alarm with `_PRW`/fixed RTC wake; Windows 98's OnNow lets software wake the
  machine at a set time, RK Ch. 30 "Overview of Power Management", `wrkc30_4.htm`). Until a kernel
  lane adds one, `hw.standby` runs only with `standby` and a person pressing a key.
- **Install and uninstall through Add/Remove Programs**: Add/Remove's Install accepts only
  `setup.exe`/`install.exe`/`.bat` on removable media (`desktop.c` `install_program`), and the
  installer's pages need input. A later step either drives the installer UI with the authored
  fixture's `/S` mode through a launch that accepts arguments for Win32 images, or adds an Add/Remove
  automation request; until then `inst.fixture` proves only that the installer opens and closes.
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
- **Desktop-launched program output** (`gfxdemo`'s benchmark line) is assumed to reach the kernel
  log through the inherited console descriptors; the GL check does not depend on it.

## 7. References

- Windows 98 Resource Kit (owner's extraction, `build/rskt`): Ch. 25 "Technical Notes"
  (`wrkc25_5.htm`: Close Program, per-thread resources freed when an application ends); Ch. 27
  Table 27.1 (`wrkc27_2.htm`: Windows Report Tool, a system report gathered for support); Ch. 26
  "Tracking Performance with System Monitor" (`wrkc26_9.htm`: measuring a local or remote computer);
  Ch. 30 "Overview of Power Management" (`wrkc30_4.htm`: OnNow wake events, timed wake).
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
