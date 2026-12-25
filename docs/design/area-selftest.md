# Area self-test (fx-area-selftest)

Foreground protection (`fx-fglock`): a valid request waits while a fullscreen
display/DOS session or a user-started game/session is live, including a
minimized game. The watcher logs the blocking reason and PID without
consuming the request's durable run ID. Once accepted while fresh, the same
request remains pending beyond the ten-minute freshness window; replacement,
cancellation and the existing once-only run record still apply. Launches of
the battery carry `DESK_LAUNCH_SELFTEST` through native and Win32 workers, so
the battery can drive its own fixtures. Its controls yield with `EBUSY` if
the user starts a separate session during a run. External Win32/DOS sessions
are conservatively treated as potential games; no private game names enter
the policy. See [the foreground policy](desktop-notice-foreground.md).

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
  fx-gamecheck: `apps/areatest/games.inc` (kind `game`: the owner's installed games, section 9), the game
  helpers and slice figures of `model.c` (`at_game_*`, `at_timedemo_*`, `slice_game`), `scripts/test/t23_games.py`
  (the lead's per-game verdict over SSH).
  fx-rtfm: `apps/areatest/ui.inc` (kind `ui`, section 10: scripted Files, common-dialog and interchange sessions in a
  scratch folder), the step grammar and its helpers in `model.c` (`at_ui_parse`, `at_key_chords`, `at_type_chords`,
  `at_label_mnemonic`, `at_bin_policy`, `at_text_equal`) and its Python mirror (`area_selftest.py parse_steps`).

## 1. Lead procedure

```
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@<ip> 'ciuki-areatest run'            # every check
ssh ... 'ciuki-areatest run only=cp.,acc.calc'                                        # a subset (id prefixes)
ssh ... 'ciuki-areatest run standby'                                                  # include Stand by: wake the machine by hand
ssh ... 'ciuki-areatest run only=fm.,cd.,w32.dialogs'                                 # fx-rtfm: Files, dialogs (section 10)
ssh ... 'ciuki-areatest run only=cxwm.,cxkb.,cxcb.,cxdos.'                            # fx-cxrtw32dos (section 13)
scp -i ... CiukiUser@<ip>:/Documents/SelfTest/AREAREPORT.TXT .
python3 scripts/test/area_selftest.py summary AREAREPORT.TXT [--selftest SELFTEST.LOG]
scp -r -i ... CiukiUser@<ip>:/Documents/SelfTest/shots shots            # the screenshots (section 7)
python3 scripts/test/area_selftest.py shots-index shots --report AREAREPORT.TXT      # shots/index.html
python3 scripts/test/t23_games.py --host <ip> [--games q3,hl,worms]                   # the games alone (section 9)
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
   of `system_ssh_parse`) it reads the request file every two seconds. A request is honoured only
   when it is at most ten minutes old (`at_request_should_launch`). On any other machine nothing is
   polled.
   fx-sshchk item 6 (trial upd12m: a desktop restart within the ten minutes ran the same request
   again, and a second request started a second run beside the first): a request runs **exactly
   once** and **one run at a time**. The desktop keeps a durable run record,
   `/Documents/SelfTest/AREATEST.RUN` (`areatest-run format=1 id= state= pid= started= changed=
   refused= refused_time=`, written with fsync and rename): the record naming the request is on
   disk before the driver starts (no record, no start), so a restart, a crash or a reboot never
   starts it again (an earlier desktop's `running` record becomes `interrupted`,
   `at_run_adopt`). While this desktop's driver lives, a new request is not started: it is
   recorded as `refused` (consumed) and `ciuki-areatest start` reports the running id; `start`
   itself refuses while a run is running or a request is pending. `ciuki-areatest cancel [id]`
   writes `/System/Settings/areatest.cancel` (`areatest-cancel format=1 id= time=`): a pending
   request is withdrawn (consumed as `cancelled`); a running driver stops after its current step
   (it reads the cancel file once a second, and the desktop asks its window to close; after 60 s
   the desktop terminates it). `ciuki-areatest status` prints the record, a pending request and
   the report's last line. Model: `apps/areatest/model.c` (`at_watch_decide`, `at_run_*`,
   `at_cancel_*`), host tests `tests/host/areatest/model_test.c` (`test_run_record`).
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
   FRAMES, WINDOW, KEY, STANDBY, INPUT, MENU_SHOW, END_TASK_DIALOG: read-only, what the user sees
   of the open End Task dialog). None of these exceed what the logged-on user can already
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
| `game` | playing an installed game from its Start menu shortcut | section 9 (fx-gamecheck): the recipe in `arg=` (`q3menu`, `q3demo`, `hl`, `worms`) drives the game to its menu or through a timedemo, with keys through the desktop's input entry, then quits it (End Task), and the desktop must compose again; `SKIP not_installed` without the executable |
| `kernel` | none | the result of the named T-boot check in `C:\SYSTEM\LOGS\SELFTEST.LOG`; `KERNEL` (unresolved) when that log is absent |
| `logon` | none (the boot's own logon screens) | fx-animfluid: every `[logon] transition kind=<show\|screen> ... frames= ... frame_max_us= ... first_us= interrupted=` record in `BOOT.LOG`, written by LOGON_UI for each screen dissolve (the first screen at boot, lock, log off, Welcome to password and back; [window-animations.md](window-animations.md) section 11). Never run by the driver (`KERNEL` until `ciuki-areatest report` reads the log). Figures `transitions frames_min frame_max_us response_ms show_ms`; fails `no_transitions`, `logon_frames_low` (a complete dissolve under 12 frames), `logon_frame_slow` (a frame interval of 20 ms or more) or `logon_response_slow` (a screen change's first frame 50 ms or more after its key or click). `show_ms` (first frame after the console came back) is a figure only The same check reads each `[desktop] reveal frames= ms= frame_max_us= interval_max_us= refused= screen= precomposed_px= precompose_ms=` record (the desktop revealed after LOGON's screen, about 13 frames over 216 ms; the last two fields since fx-animfluid round 5: what the frames refused while concealed composed): figures `reveal_frames` (fewest), `reveal_ms` (longest) and `reveal_precomposed_px` (the least; 0 on a record from before round 5 or a reveal composed after the activation, a figure only); fails `reveal_frames_low` (under 10 frames) or `reveal_frame_slow` (`frame_max_us` or `interval_max_us` of 20000 or more); without a record there is no verdict (animations may be off) |
| `session` | none (the session's own start and screens) | fx-animfluid: the desktop's records of the whole `BOOT.LOG`, outside the slices. `[desktop] stall stage=<stage> ... input_pending=<n>` (figures `stalls` = records with `stage=idle`, no input pending and no `display=refused`; `stalls_startup`, `stalls_other`, `stall_max_ms`), `[desktop] startup entry_ms= shell_ms= services_ms= display_ms= recovery_ms= total_ms=` (`start_ms`), `[desktop] session first-frame ms= concealed=` (`first_frame_ms`), `[desktop] wallpaper source=<preload\|cache\|decode\|miss> ms=` (`wallpaper`, `wallpaper_ms`), `[desktop] registry-daily ms= made= result= thread=<worker\|none>` (`daily_ms`), `[desktop] start-menu first-frame ms= items= scene_px= ... scan_pending=` (`menu_ms`, the slowest) and `[desktop] first-frame name=<files\|control> ... total_ms=` (`files_ms`, `control_ms`, the slowest). Never run by the driver (`KERNEL` until `ciuki-areatest report` reads the log); run it together with the checks that open those screens (`only=shell.session_fluid,shell.menu,shell.files`). Fails `no_session_records` (no `[desktop] startup` record: an older image), `idle_stall` (an idle or concealed desktop owed a frame for 500 ms with no input: the stall observer of `apps/desktop/desktop.c`), `startup_blocked` (a `stage=startup` record: the start blocked for 500 ms with the first frame owed), `daily_on_desktop` (the Registry Checker request not on its worker), `start_menu_slow` (a first frame 100 ms or later), `files_slow` or `control_slow` (a window 500 ms or later after the click; fx-animfluid round 4, lead decision 5: judged on warm starts only: a start whose image the kernel read from the disk, `[launch-stage] name=<files\|control> pid= ... disk_bytes=` above 0 joined to the `first-frame` record by `pid`, gives the figures `files_cold_ms`, `control_cold_ms` and no verdict; boot 57's cold Files start read 2,383,872 bytes in 265 ms before the program ran). A screen that was not opened leaves no figure and no verdict. Thresholds: J. Nielsen, "Response Times: The 3 Important Limits" (1 January 1993, excerpt from *Usability Engineering* chapter 5, update added 2014; https://www.nngroup.com/articles/response-times-3-important-limits/, fetched 2026-11-21): "0.1 second is about the limit for having the user feel that the system is reacting instantaneously" (the Start menu's 100 ms) and "1.0 second is about the limit for the user's flow of thought to stay uninterrupted, even though the user will notice the delay"; the Files and Control Panel limit is half of that second (500 ms, lead decision 2026-11-21: the trial machine showed Files after 937 ms and the delay was reported); Windows 98 reference for the worker: Registry Checker backs up the registry "each day following a successful Windows 98 system startup" (Resource Kit chapter 27, `wrkc27_2.htm`), not inside it |
| `ui` | a short scripted user session (fx-rtfm, section 10) | `steps=` runs in `/Documents/SelfTest/AreaTest` (or optional mounted-media scratch, section 12), created empty before the first step and removed after the last: files and folders made by the script, the program opened on it (`open:files %S`), keys through the desktop's input entry to the focused window, menu and dialog access keys looked up in the program's own catalogue, dialogs found in the desktop's window list, and each operation's effect read back from the file system (`exists`, `absent`, `size`, `count`, `readonly`, `alias`, ...). FAIL `step<N>_<verb>` at the first step that does not hold within 10 s (figures `steps=` done, `dialog_title=`/`title=` seen); SKIP `recycle_bin_deletes_at_once` or `delete_confirmation_off` when this user's Recycle Bin Properties would change what Delete and Undo mean (`binpolicy`). Not a window kind for the fx-deskopen figures: its verdict is the operation's |

## 4. Manifest

`config/area-selftest.lst` is staged as `/System/AreaTest/AREATEST.LST` and read by the driver and
`ciuki-areatest`. Lines:

```
format 1
area <0-8> <key> "<name>"
check <id> kind=<kind> area=<0-8> bound=<ms> [program=<name|/path>] [arg="..."] [kernel=<id>]
      [steps="<verb[:operand]>;..."] [expect="<log text>"]... [reject="<log text>"]... rows=<ID,...>
row <ID> area=<0-8> [gap=<reason>]
```

Areas: 0 core (boot, sessions and the other rows outside the eight lanes), then the eight areas of
`fx-areas.md`. Every row of sections 1-29 and the external-format gaps of the inventory appears
exactly once, in inventory order (`area_selftest.py check-manifest`, host test). A row without a
check carries `gap=` and is reported `UNCHECKED`. Predicates are substrings of BOOT.LOG lines with
`*` matching any bytes, `%PID%` the check's process id and (filesperf4) `{<=N}`, `{>=N}`, `{<N}`, `{>N}` matching a run of decimal digits whose value satisfies the bound (a number must be present; more than 18 digits never match; a `{` that is not a bound is a literal), at most eight of each (`AT_PREDICATES`, fx-wormsmatch round 2: the most the
slice's 8-bit hit masks hold; six from fx-t23verify, four from fx-endtask, three before), 95 bytes. The bound predicates are how a timing that a program writes to the log (Files' `click_to_rows_us`) becomes a pass/fail figure.
`steps=` (fx-rtfm) belongs to kind `ui` only and must parse (`at_ui_parse`, its Python mirror `parse_steps`): a
script error stops the manifest on the host, not the run on the trial machine; a ui line may be 1023 bytes, `steps=` 639.
**Area lanes add their checks here** (fx-areas.md rule 3) and remove the row's `gap=`; the host
test then requires the new rows to exist and the C and Python parsers to agree.

## 5. Reports

`AREATEST.LOG` (the driver) and `AREAREPORT.TXT` (`ciuki-areatest report`) share the grammar of
`model.c`:

```
CiukiOS area self-test format=1 run=<hex8> request=<hex8> build=<uname release> started=<unix>
EVALUATED driver_complete=1 log_slices=<n> kernel_checks=<n> shots=<n> [aborted=1 aborted_by=<id> abort_reason=<r>]  (AREAREPORT only)
CHECK PASS|FAIL|SKIP|KERNEL|PENDING <id> kind=<k> area=<a> ms=<n> pid=<n> rows=<ID,...> [reason=<r>] <figures>
SHOT <check id> <file>.bmp                                             (one per picture, after the CHECK lines)
RUNNING <id>                                                           (AREATEST.LOG while running)
ROW PASS|FAIL|SKIP|KERNEL|UNCHECKED <ID> area=<a> checks=<id,...> [gap=<reason>]
SUMMARY checks= passed= failed= skipped= unchecked= kernel= rows= rows_pass= rows_fail= rows_skip= rows_unchecked= rows_kernel= ms= [aborted=1 aborted_by=<id> abort_reason=<r>]
```

fx-areafix item 4: a run the driver stopped before its last check (a failed cleanup, a settings
rollback that failed, a process it cannot identify, the window closed or cancelled, the desktop
gone) carries `aborted=1`, the check after which it stopped and why in its SUMMARY line, and
`ciuki-areatest report` repeats them on the EVALUATED line, prints `ABORTED after=<id>
reason=<r> pending=<n>` and exits non-zero; `scripts/test/area_selftest.py summary` prints the
same ABORTED line (`--json`: `aborted`) and exits 2. A check keeps its **first** failure reason
(`model.c` `at_fail_reason`); a later different one is added once as the figure `then=<r>`
(before, the last failure overwrote the cause, e.g. `anim_frame_slow` hid `process_lingers`). In
a check's log slice the forbidden-record test (`log_reject_seen`) is evaluated before the missing-
record test (`log_expect_missing`).

Row status: FAIL if any of its checks failed; UNCHECKED without a check or when one never ran;
KERNEL while a T-boot check is unresolved; PASS when at least one check passed and the others
passed or skipped; SKIP when all skipped. `report` turns a driver PASS into FAIL when a predicate
is not met in the check's BOOT.LOG slice (`log_expect_missing`, `log_reject_seen`,
`log_marks_missing`). Figures use the T-boot value alphabet. `done (runtime)` in the inventory is
still set by the lead from this evidence, for the image SHA-256 it ran on (AGENTS.md, Testing).

fx-u13anim: the existing 300 ms post-check repaint grace ends before the `end`
log marker. Window/process disappearance can precede the compositor's close
record (upd13b: Task Manager's close followed its check's end marker). Keep
that record in the originating slice. The check's duration and close/exit
figures are finalised before the grace as before; no threshold or delay is
added. A motion outliving that grace remains a measurement coverage limit.

fx-deskopen: every check that opens a window (program, input, files, win32, dos, installer) also
reads the desktop's `[desktop] first-show pid=<pid> ...` record of its window and every
`[desktop] animate ...` record in its slice, without manifest predicates (`model.c`
`slice_windows`). Figures: `show_ms` (click to the complete window on the screen), `partial`
(frames that showed it before that), `zoom` and `zoom_to_show_ms`, `anim`, `anim_fps` (lowest),
`anim_frame_max_us` (highest). The check fails with `partial_frame` (not its 3 s placeholder),
`zoom_over_window` (an opening zoom over a window already shown), `anim_fps_low` (< 50) or
`anim_frame_slow` (a frame of 20 ms or more). `show_ms` against the ~250 ms target is a figure
only. Since fx-animfluid round 5 (lead decision 2026-11-22) a window that opens with its own image
counts as shown at the motion's first frame (the record's `image=1`, `zoom=0`), not ~200 ms later at
its end; the `[desktop] first-frame` record of the same window ends there too. Design: `window-animations.md` section 9. fx-animfluid: an animate record that names its
planned duration (`duration_ms=`, 200 for programs, 120 for dialogs) must have drawn one frame a
60 Hz refresh: fewer than `duration_ms*60/1000 - 1` frames (11 of 200 ms, 6 of 120 ms) fails
`anim_frames_low`; figures `anim_frames` (the fewest frames of such a record) and `anim_cap` (the
lowest `cap=` scale cap in permille, 1000 when no record names one). Records without
`duration_ms=` are not checked for it. A record with `cap=0` is a change without a moving image (a
window larger than the frame budget: its hold alone, `window-animations.md` section 12.3): only its
`frame_max_us` is judged (`anim_frame_slow`), not its fps or frame count (figure `anim_cap=1`).
fx-animfluid round 4: the record also says `image=` (1 when the window's image moved; the record
prints a cap of 0 as 1000, so `image=0` is what marks such a change), `ring_px_max=` and
`ring_rows=` (a close or minimise whose box kept off-screen rows and showed what its image
uncovered by engine copies, `window-animations.md` section 14). `image=0` is judged as `cap=0`;
`image=0` with `ring_rows` above 0 fails `anim_ring_no_image` (the large window was not carried);
figure `anim_ring_px` (the largest engine-copied part of a box in one frame).
fx-anim3d: the record also says `path=` (3d, blit, cpu), `tex_upload_us=`, `gpu_frames=`,
`gpu_us_max=`, `gpu_px_max=`, `gpu=` (the 3D path's state, `window-animations.md` section 16.4) and
`gpu_rate_ps=` (the measured 3D rate the choice was made with).
A record the 3D engine carried has `image=1` and is judged as every window animation: the fps, frame
time and frame-count thresholds apply to maximised windows too. `image=0` with `gpu=` slow, memory,
late, fault, disabled, unavailable or uncalibrated fails `anim_3d_no_image` (a large close or minimise
the 3D path should have carried drew no image; uncalibrated: it came before the session's calibration
measured the 3D rate); `gpu=` refused, busy, lease, yield, cursor and off are the
adapter's or the session's state and are judged as `image=0` before. Figures `anim_gpu` (records
the 3D engine carried) and `anim_gpu_us` (their longest 3D frame). Report lines may be 768 bytes
(`AT_LINE_MAX`; the animate record passed 450).
fx-anim3d round 2: the record adds `start_us=` (from the click to the end of the first frame that showed
the window image moved) and `gpu_start_us=` (the 3D motion's predicted start); figure `anim_start_us` (the
longest `start_us` of the records with `image=1`, report only: the lead's target for a maximised window is
about 30 ms). `gpu=start` (a window round 4 moved with its own image sooner than the 3D path would have
started, `window-animations.md` 16.7) is no failure: its record carries round 4's image. `gpu=load`
(this machine's strips would not be in within 300 ms: no write-combined alias) is one of the
`anim_3d_no_image` reasons when the record has no image.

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
  otherwise it deletes the picture. **Claim (fx-testsgreen).** fx-animhw measured the waiter's own shell
  (`ciuki-sh`, writing ~833 KB pictures) at 39-54 % of the CPU during the next window's animation on the
  trial machine: a capture and write that outlast the driver's 3 s wait run while the next check opens its
  window. The waiter therefore answers a fresh request *first* with a claim (`result=-4095`,
  `AT_SHOT_CLAIMED`, `file=-`) and only then captures and writes; the driver, seeing the claim for its
  serial, keeps waiting for the final ack for up to `AT_SHOT_SERVE_MS` (20 s) instead of 3 s, so the picture
  is complete before the driver does anything else. The wait is in `shot_ms`, outside every check's `ms` and
  every animation figure. A waiter that never claims is still given up on after `AT_SHOT_WAIT_MS`, and a
  claimed capture that exceeds `AT_SHOT_SERVE_MS` is withdrawn and counted as `shot=none` like any other miss.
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

## 9. Games (fx-gamecheck, 2026-11-21)

**Why.** upd12j passed the host suites, the QEMU smoke and this self-test and still broke Quake III (black screen
after the match loaded, then the whole PC hung), Half-Life (never reached its menu) and Worms (crash) on the trial
machine: no check launched a real game. The `games` checks play the owner's installed copies on the trial machine,
over SSH, before any package. The games are the owner's: they are never copied, shipped or tracked; on a machine
without them each check is `SKIP not_installed`.

**Lead procedure.**

```
python3 scripts/test/t23_games.py --host <ip>                    # all games: ciuki-areatest run only=games
python3 scripts/test/t23_games.py --host <ip> --games q3         # one game (q3 = both Quake III checks; hl; worms)
python3 scripts/test/t23_games.py --report AREAREPORT.TXT        # the verdicts of a copied report
ssh ... 'ciuki-areatest start only=games.hl'                    # or by hand, as any area check (section 1)
```

The script runs `ciuki-areatest run only=<prefixes>` (start, wait with the screenshot server, report), copies
`AREAREPORT.TXT` and `shots/` to `build/lead-scratch/gamecheck/<time>/` (`--out`), and prints one verdict per game
with its figures and what its reason means. Exit 0 every selected game passed, 1 a game failed, 2 no complete
report, 3 nothing was played (every game skipped). When the SSH session ends without a report (the machine hung or
lost the network), it prints the last `[areatest] heartbeat` the netlog receiver kept
(`legacy/local/physical/unknown/net/boot-*.log`, `--netlog`). Nobody may use the machine meanwhile.

**Launch as the Start menu launches.** The Start menu opens a shortcut with `fm_launch_resolve` and
`ciuki_win32_shell_launch` (`customize_runtime.inc` `custom_open_path`); the driver's `shell-open` of an absolute
path runs the same resolver and launcher (`desktop.c` `shell_open_path`, the links worker). `games.inc` finds the
shortcut in the user's Start Menu (contract folder 12, CSIDL_STARTMENU) and the common one (35), as the menu
shows both: a CiukiOS `.lnk` (`CIUKLNK3/4`, the format Win32 installers write through IShellLink,
`sdk/win32/shell/link.c`) whose target is the executable in any spelling (`C:\Programs\Q3DEMO\quake3.exe` and
`/Programs/Q3DEMO/quake3.exe` are one file, `at_game_path_equal`), the one with the fewest arguments. A recipe
without switches opens that shortcut file itself; Quake III's recipes open a copy,
`/Documents/SelfTest/gamecheck.lnk`, with the switches appended (same target, working directory and show
state). The Win32 loader applies the executable's shims either way (`[win32] start ... shims=`, figure `shims`).
Without a shortcut the executable is opened as a double-click opens it (`via=exe`, its folder as the working
directory).

**Recipes.**

| Check | Recipe | Steps | Driver verdicts |
| --- | --- | --- | --- |
| `games.q3.menu` | `q3menu` | Quake III Arena demo (1.11) with `+set logfile 2` (a `set` line keeps the id logo); the console log (`demoq3/qconsole.log`, read every 3 s) must show the UI VM loaded within 60 s; 15 s more on the menu; screenshot `menu`; quit | `no_console_log`, `no_menu`, `exited_*`, `not_responding_*`, `quit_timeout`, `desktop_not_restored` |
| `games.q3.timedemo` | `q3demo` | `+set logfile 2 +set timedemo 1 +set gc_a "demo demo001; set nextdemo vstr gc_b" +set gc_b "demo demo002; set nextdemo vstr gc_a" +vstr gc_a`: the demo's own `demo001` and `demo002` (`demoq3/pak0.pk3`, [f7 record](../validation/f7-quake3-demo-2026-10-25.md)) in turn as timedemos, at least `AT_GAME_RUN_MS` (2 minutes) and one result line; screenshot `ingame` after a minute; quit | figures `td_runs td_fps td_min td_frames`; `fps_low` when a run's average is under `AT_GAME_FPS_FLOOR`; `no_timedemo`, `q3_error` (an `ERROR:` line, figure `q3_error`), and the above |
| `games.hl` | `hl` | Half-Life from its shortcut; the launcher plays `media\sierra.avi` and `media\valve.avi`: 96 presses of Z (no menu mnemonic) meanwhile, as fx-ghl/acc-hl (upd12j: `client_drop pending=128`, menu never shown); then its `Half-Life` window drawn and answering within 90 s; screenshot of that window; Q (`&Quit`), Enter on its confirmation | `no_menu`, `exited_*`, `not_responding_*`, `quit_timeout`, `desktop_not_restored` |
| `games.worms` | `worms` | Worms Armageddon from its shortcut; 20 s of intro (DirectDraw, full screen), screenshot `intro`, Escape twice, 15 s on the menu, screenshot `menu`; quit | `error_dialog` (a window titled `Error`, other than the CD prompt), and the above; **SKIP** `cd_absent` when the box is Worms' own "Please insert the Worms Armageddon CD" prompt (the CD is a missing fixture, not a defect; figure `dialog` keeps the text) |

While a game runs the driver writes `[areatest] heartbeat <check> phase=<p>,t=<s>,pid=<pid>,alive=<0|1>` to the
kernel log every `AT_GAME_HEARTBEAT_MS` (5 s, from the window loop, so every wait keeps it) and
`[areatest] phase <check> <p>` at each change (`launch`, `intro`, `menu`, `menu-wait`, `timedemo`, `quit`,
`desktop`, `done`): after a hard hang, the netlog copy names the game and phase that ran last. Liveness while
watching: every process of the launch gone is `exited_<phase>`; the desktop's PING unanswered five polls in a row
(about 5 s; the window's `not responding` flag or a PING older than 3 s) is `not_responding_<phase>`.
**Half-Life quit (fx-cxhlquit).** Both `hl` and `hlnew` use the launcher's `&Quit` mnemonic
(Q, set-1 code 16); `hlnew` first presses Esc (1) to return from play to that menu. The driver
waits 1 s after Esc, gives the game's current window the focus, then presses Q. A newly opened
confirmation window of this launch gets Enter (28, the default `&Ok`), using the same snapshot
and confirmation handling as the other games. The private installed executable's dialog resources
contain `&Quit` and confirmation dialog 174 has `&Ok`/`&Cancel`; the quit handler at 0x45efe0
constructs that dialog, requires result 1, then queues `quit` (0x45f0ca). No game payload is copied.
This follows the lead's disassembly in [fx-hlperf section 5](../validation/fx-hlperf.md#5-quit-with-altf4-leads-note).
Microsoft's [WM_SYSCOMMAND reference](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand)
says that handled commands return zero and unhandled commands go to DefWindowProc;
[Closing the Window](https://learn.microsoft.com/en-us/windows/win32/learnwin32/closing-the-window)
describes the application's right to decline or confirm WM_CLOSE. The decision is to exercise
Half-Life's menu, without altering the OS close semantics or relying on an enabled developer console.
`quit_via=menu_quit` proves the requested route. After 15 s without the whole launch ending (or
immediately on a refused menu key), cleanup tries Alt+F4, then End Task after another 15 s; the
whole quit is bounded to 45 s. Before any fallback, the driver writes
`[areatest] quit-fallback <check> player_quit_failed`; both Half-Life manifest checks reject that
record and the driver also fails `quit_fallback` even if cleanup succeeds. A hang cannot pass.
The fallback path is appended to `quit_via` (`menu_quit,alt_f4,end_task`, with a dialog suffix when needed).

**Other games' quit** is the user's (fx-endtask): Alt+F4 to the game's focused window (the driver gives it the focus with Switch
To first and never sends Alt+F4 while no window of the game holds it: on the desktop Alt+F4 opens Shut Down). The
desktop's Alt+F4 is `desk_user_close`, WM_CLOSE through SC_CLOSE, which Quake III turns into its own `quit`
(`win32/win_wndproc.c`); a window the game opens then (a confirmation) gets Enter, its default button, every 4 s.
A game not ended 15 s after Alt+F4 gets Close Program's End Task, as a user does next; End Task alone when the keys
cannot reach it (figure `keys_error`). fx-q3stab round 2: "This program is not responding" opened for a process of the
launch (End Task on a window still "Closing..." opens it at once; a game that stops answering after Alt+F4 gets it after
the HungAppTimeout) is answered as a Windows 98 user answers it: the driver reads it with AREATEST `END_TASK_DIALOG`
(`protocol.h`: kind, process, window, focus, the End Task button's mnemonic key), gives it the focus with Switch To
when it lost it, and presses that key through AREATEST `INPUT`; the desktop takes it as the button and terminates the
process (`desk_end_task_choice`, SIGKILL: TerminateProcess). A Win32 dialog takes a push button's mnemonic, alone or
with Alt, as a click (Microsoft, "Dialog Box Keyboard Interface", BM_CLICK); the desktop's dialog ignores Alt chords, so
the letter alone is sent. Never a dialog of another process or of the end of the session (`at_dialog_action`). The
check still fails on the report's reject of the dialog record below; the game no longer stays. Figure `quit_via` =
`alt_f4`, `alt_f4,end_task` or `end_task`, followed by `,dialog_end_task` (`,dialog_yes` for the MS-DOS warning) when
the dialog was answered (`dialog_error=<errno>` when it could not be). Every
process must end within 30 s (45 s for Half-Life, `quit_ms`, `quit_timeout`). The same answer ends a program whose End Task opened the dialog
in the other kinds' close (`close_program`): the check keeps its `close_timeout`, with figure `ended_by=dialog_end_task`,
and no dialog outlives it. Before fx-endtask the driver used End Task first, which armed the
desktop's HungAppTimeout on every window of the game: on trial d44cde08 Worms' hidden OLE window, still present
while ExitProcess ran, brought "This program is not responding", left on screen after the exit. **Desktop
restored**: after the end the driver changes its own label and the desktop must compose at least one frame
(AREATEST STATS, `desk_frames`); a lease never released or a desktop that never took the screen back composes
nothing. The counters are the desktop's totals since it started (`desk_stats_total`); before fx-endtask they were
the 2 s sample window `performance_sample` zeroes, so a read across a sample boundary underflowed
(`desk_frames=18446744073709551598` on d44cde08). A count that goes backwards is `stats_went_back`, never a figure.
**Install path.** When the manifest's path is absent, the game is found from its Start menu shortcut: a shortcut
whose target has the same executable file name and exists (`at_game_same_executable`, figure `installed=start_menu`);
`SKIP not_installed` only without one. App Paths is in the Win32 registry store, not read by the native driver.

**Records (`ciuki-areatest report`).** The manifest predicates (each named emitter is pinned by
`tests/host/test_area_selftest.py`): Quake III and Worms need the lease grant (`result=0`), its first presented frame
and its release (`[win32] display lease=revoke pid=<pid>`, `win32_presenter.c`); Quake III rejects
`[gl] provider=software reason=` (the software fallback) and any `present_lease=holder-fault`; Half-Life needs the
intro's `CiukiAVIWindow`, the menu's `&New Game` button shown and the desktop's `Half-Life` window, and rejects
`[desktop] client_drop` and `desktop-connection-lost`; every game rejects `[win32] crash pid=<pid>` and (fx-endtask)
`[desktop] end task dialog kind=not-responding pid=<pid>`: "This program is not responding" opened for the game. `games.worms.match`
(fx-wormsmatch round 2) also rejects `[user32] paint-unvalidated hwnd=* class=Worms2 `: USER's record of the game
window answering 256 WM_PAINT in a row without validating (`sdk/win32/user32/messages.c paint_unvalidated`), the
upd12r black screen after Quick Play. `model.c`
`slice_game` adds, per game check: `gl_s` (seconds with a `[3d] second pid=<pid>` record of the Savage DRM),
`gl_fps`/`gl_p10` (median and 10th percentile of whole frames per second over the seconds at 2 fps or more:
loading seconds do not count), `presents` (the highest `frames=` of the 2D lease's `[display] present at=` records,
DirectDraw), `shims`, `dialog` (the game's first MessageBox text, e.g. Worms' `Please insert the ... CD`). Quake III
fails `probe_blocked` when the boot's last `[3d] probe ... result=` was `blocked` (anywhere in BOOT.LOG, before the
slice), `no_3d_frames` without a `[3d] second` record, `fps_low` when the median is under the floor; Worms fails
`no_presents` with fewer than two presented frames (a black lease); any game fails `error_dialog` with a MessageBox, except that Worms' "Please insert the Worms Armageddon CD" box ends the check as SKIP `cd_absent` (fx-testsgreen), whether the driver already stopped at the window titled `Error` or the slice shows the box after a pass.

**Frame-rate floor.** `AT_GAME_FPS_FLOOR` = 12 fps, from the best earlier T23 Quake III session in the netlog
archive: `legacy/local/physical/unknown/net/boot-000030-da2b6d17-...log`, the longest in-game run (129 s between
loading screens) at median 19.7 fps, mean 19.2, 10th percentile 12.0 (the other sessions: medians 9-17 fps). A
timedemo average or an in-game median under that session's 10th percentile is a regression. The timedemo of the
demo has never run on the T23: its figures (`td_fps`) are recorded for the next floor review.

**Screenshots** go through section 7's waiter as whole-screen pictures (`<check>-menu`, `-ingame`, `-intro`; the
Half-Life menu is a desktop window and is cropped to it). A full-screen lease may refuse the panel capture: the check
then records `shot_err=<errno>` (or `shot=none` without a waiter) and is not failed.

**Limits and decisions recorded.**
- The menu proofs are records, not pictures: Quake III's UI VM loaded (console log), Half-Life's `&New Game`
  button shown; Worms has no record that names its front end, so its menu is "the game kept its lease and answered
  the desktop for 15 s after Escape" plus the 2D present count. A record of the Worms front end needs a Win32-side
  diagnostic; until then the `menu` screenshot is the lead's evidence.
- Quake III writes `qconsole.log` (its own console log) into its game folder (`demoq3`); a previous one is
  overwritten by Quake III itself. The desktop user must be allowed to write there (an administrator; `/Programs` is
  PROGRAM class), as Quake III already needs for `q3config.cfg`.
- `vstr` and multi-word `set` are Quake III 1.32 source behaviour (GPL release); the 1.11 demo is assumed to share
  them. If the loop does not start, `qconsole.log` shows `Unknown command` and the check fails `no_timedemo`, with
  the log on the machine for the lead.
- A game that ignores WM_CLOSE is ended through "This program is not responding" (the second End Task opens it,
  `client.c` `desk_task_end`; its End Task is the process's termination): fx-q3stab round 2, `quit_via=...,dialog_end_task`.
  Before, the driver did not answer the dialog and `quit_timeout` left the game running. fx-q3stab: a game check whose executable still has a running instance (process
  list name, `at_game_process_is`) is not started again: it fails `previous_instance_running` with figure
  `running_pid` (trial d44cde08: four Quake III instances, the two leaked ones kept the display lease from the next).

**Sources.** id Software, Quake III Arena GPL source (github.com/id-Software/Quake-III-Arena):
`code/win32/win_wndproc.c` (WM_CLOSE appends `quit`), `code/qcommon/common.c` (`Com_ParseCommandLine` splits on
`+` outside quotes; `Com_AddStartupCommands` counts only non-`set` lines; `logfile 2` unbuffered,
`FS_ForceFlush`), `code/qcommon/cmd.c` (`Cbuf_Execute` splits on `;` outside quotes), `code/qcommon/cvar.c`
(`Cvar_Set_f` joins the words after the name), `code/client/cl_main.c` (`CL_DemoCompleted` prints
`%i frames, %3.1f seconds: %3.1f fps` then runs `nextdemo`, `CL_NextDemo` clears it first),
`code/qcommon/files.c` (`FS_FOpenFileWrite` writes below `fs_homepath`/`fs_gamedir`). Windows 98 Resource Kit
(`build/rskt`): Ch. 12 "Overview of Multimedia" (`wrkc12_1.htm`: DirectDraw's full-screen page flipping and
Direct3D, the APIs these games use) and "Buying a Multimedia Computer" (`wrkc12_4.htm`: the Entertainment PC 98
class is defined by games), Ch. 25 "Technical Notes" (`wrkc25_5.htm`: Close Program ends a task, per-thread
resources freed). The repository's own evidence: `tests/suites/acc-hl.json` (fx-ghl's intro key presses and menu
records), the T23 netlog sessions above, `docs/validation/f7-quake3-demo-2026-10-25.md` (the demo ships
`demo001.dm3` and `demo002.dm3`).

## 10. Scripted sessions: Files, common dialogs, file interchange (fx-rtfm, 2026-11-22)

**Why.** Beta item 10 (`build/codex/beta-gap-audit-2026-11-22.md`): the Files/Explorer (FM), common-dialog (CD) and
file-interchange (XF) rows had host evidence only. Opening Files proves it starts; it does not prove that Delete
reaches the Recycle Bin or that Undo brings a file back. Kind `ui` performs the operation as a user does and reads the
result back.

**Safety on the owner's machine.** Every file a script names is under `/Documents/SelfTest/AreaTest` (the self-test's
own report folder; a leftover of an interrupted run is removed first), created by the script, and the folder is removed
after the last step whatever the verdict (read-only files are made writable first; figure `scratch_left=1` if it could
not be). A session is never driven in a window someone else has open (`open` refuses a reused window). After a failed
step the driver presses Escape twice (a menu, an inline name editor or a dialog backs out) and ends the program with End
Task. A Delete passes through this user's Recycle Bin and is taken back out (Undo, or Restore in
`fm.recycle_restore`): that round trip is part of what the FM rows prove. The user's Undo history is not touched
(round 2, lead decision 1): the driver starts every Files session with `--areatest-undo` before its argument
(`at_ui_private_argument`), and that Files process journals its operations in a private Undo context
(`apps/files/operations.h` `fm_undo_private`: `areatest.undo` and its lock beside the user's `files.undo` in the
session's personal settings folder), which it empties when it starts and when it exits. No menu, shortcut, shell
verb or other program passes the option (host test `UiSessions.test_files_sessions_use_a_private_undo`); the host
test `private_undo_tests` (`tests/host/desktop/file_operations_test.c`) runs the checks' rename, Recycle Bin delete,
copy, move and their Undo in the private context and finds the user's journal byte for byte unchanged and its levels
still undoable. Round 3 (item 0), with fx-bigfolders' rewritten journal (any number of items per level, a level
above 64 KiB of inline records spilled to `"<journal>.L<n>"`): the private context's spill files are
`areatest.undo.L<n>` in the same folder (the name follows `FM_UNDO_FILE`), its start and exit clear (`undo_clear`)
remove them with the private journal, and the user's sweep never matches them; host test `private_undo_spill`
(`tests/host/desktop/files_bigfolder_test.c`, real host files) records a 10,000-item user level (`files.undo.L1`), two
spilled private levels of 2,000 items, a user-side operation and its Undo while the private spill files exist, the
private Undo from its own spill file and the exit clear, and finds the user's journal and `files.undo.L1` byte for byte
unchanged. Ctrl+Z is pressed only right after the script's own rename or delete and only when `binpolicy` found
the Recycle Bin route on (otherwise a Delete is permanent and the Recycle Bin rows cannot be shown: SKIP). Nothing
needs media: no floppy, CD, USB stick, network server or printer is used.

**Language.** `alt:` and `letter:` press the access key of `<domain>|<context>|<msgid>` as the program translates it
(`ciuki_dpgettext`, the session's UI language), `dialog:@...` and `title:@...` compare translated titles: the same
script runs in English and Italian. The host test `UiSessions.test_translated_labels_exist` requires every such msgid
in the domain's catalogue with its context, used by the program's source, with an ASCII letter or digit access key in
both languages. Typed text is limited to letters, digits, '.' and space, whose set-1 keys agree on the US, Italian and
German layouts (as section 3's `files` kind assumes for type-ahead).

**Checks** (bounds from the existing checks' trial timings: a program check 20 s, the folder-change check 60 s; each
`type` step waits 1.1 s so a list's type-ahead run starts afresh, libdeskui `list.c list_find`):

| Check | Rows | What it does and proves |
| --- | --- | --- |
| `fm.rename_undo` | FM-12, FM-17 | F2 on `alpha.abc`, Ctrl+A selects the whole name, then types `bravo.xyz`: the extension warning (`Rename`) appears, Yes renames; Ctrl+Z (Undo Rename, a move job) brings `alpha.abc` back |
| `fm.delete_undo` | FM-13, FM-17, CD-1 | Delete asks `Confirm File Delete` (a message box: an owned window of Files, record `[desktop] window ... owner=<id>`), Yes removes the file; Ctrl+Z restores it, which only a Recycle Bin delete allows; Shift+Delete asks again and removes it for good |
| `fm.recycle_restore` | FM-23 | the file deleted to the bin is found in Go > Recycle Bin by its original name and the item's context menu (Application key) Restore puts it back in its original folder. Not File > Restore: in English the bin's File menu gave R&estore and &Empty Recycle Bin the same access key (E), so the key only highlighted (round 2: Empty Recycle &Bin, as Windows 98, and the access-key lint of `docs/design/localization.md`); the context-menu route is kept |
| `fm.clipboard` | FM-14, FM-18, FM-21 | Ctrl+C / Ctrl+V into a folder holding a smaller `echo.txt`: `Confirm File Replace`, Yes replaces it (size 1000); Ctrl+X / Ctrl+V moves `foxtrot.txt`; Ctrl+A, Ctrl+C, paste into `tango` copies both |
| `fm.paste_shortcut` | FM-15 | Edit > Paste Shortcut after Ctrl+C creates a CiukiOS shortcut (`CIUKLNK`) in the folder |
| `fm.copy_to` | FM-16, CD-7 | Edit > Copy To Folder and Move To Folder open Browse for Folder (`du_folder_dialog`) on the current folder; Right, type-ahead `sub`, Tab Tab to OK, Enter: copied / moved |
| `fm.copy_progress` | FM-20 | a 32 MiB copy shows the `Copying...` progress dialog (photographed) and completes; predicates `[files] job=copy start items=1 bytes=33554432` and `... done ... errors=0` |
| `fm.attributes` | FM-24 | Alt+Enter opens the file's Properties, Alt+access key of Read-only, Enter (OK): the FAT read-only attribute is set (`ciuki_file_info_get`); again: cleared |
| `fm.new_items` | FM-11 | File > New > Folder and New > Text Document create a folder and a file (counted, so the localized default names do not matter) |
| `fm.lfn_alias` | FM-22 | a file with a long name has a FAT 8.3 alias other than its name (the file-info record Properties shows as MS-DOS name); its Properties sheet opens (photographed) |
| `fm.drive_properties` | FM-29 | Alt+Enter in C:'s root opens `Drive Properties` (capacity pie, label, Tools; photographed) |
| `fm.favorites` | FM-37 | Favorites > Organize Favorites opens its dialog (photographed) and closes; nothing is added to the user's Favorites |
| `fm.quickview` | FM-32 | Quick View opens a scratch text file, settles and closes |
| `cd.print_dialogs` | CD-3 | CiukNote's Ctrl+P opens `Print` and File > Page Setup opens `Page Setup` (libprint), each closed with Escape (nothing printed) |
| `cd.edit_undo` | CD-10 | CiukNote: typed `xy`, Ctrl+Z (one level, the typing run), typed `q`, Ctrl+S: the file reads `baseq` |
| `fm.arrange` | FM-3 | View > Large Icons, then View > Arrange Icons by Size, by Type and by Name, then Line Up Icons on three files whose name, size and type orders all differ; Files' record `[files] arrange pid=<p> action=sort\|lineup by=<key> descending=<0\|1> view=<view> auto=<0\|1> items=<n> order=<first names>` (round 2, `apps/files/app.c arrange_record`) must list them in each order. Auto Arrange is not driven (the steps are at the 640-byte script limit) |
| `cd.filedlg` (kind `win32`) | CD-8 | `rtfm-filedlg.exe`: the Explorer-style GetOpenFileName and GetSaveFileName of COMDLG32 on the fixture's scratch folder; a hook at CDN_INITDONE checks the folder (CDM_GETFOLDERPATH) and the shell view's list (two `*.txt` files listed, `other.dat` filtered out), types a name (CDM_SETCONTROLTEXT, edt1) and presses OK; the returned path, nFileOffset and nFileExtension, and lpstrDefExt appended by Save As |
| `xf.bitmaps` (kind `win32`) | XF-1 | `rtfm-bitmaps.exe`: LoadImage(IMAGE_BITMAP, LR_LOADFROMFILE) of BITMAPCOREHEADER 24 and 4 bpp, BI_RLE8 (encoded, absolute, delta, end of line), BI_RLE4 and a BITMAPINFOHEADER file whose bfOffBits leaves 20 bytes; size (GetObject) and every defined pixel (GetDIBits, within 8 per channel for a 15/16 bpp display) |
| `xf.icons` (kind `win32`) | XF-2 | `rtfm-icons.exe`: RT_GROUP_ICON/RT_ICON images in 32 bpp BI_RGB with alpha, 16 bpp BI_BITFIELDS, BITMAPV5HEADER and PNG layouts (LoadImage(IMAGE_ICON)), a 1 bpp CUR file (LoadImage(IMAGE_CURSOR, LR_LOADFROMFILE)) and its RT_CURSOR twin: GetIconInfo kind and hotspot, the colour bitmap's opaque half and the mask's transparent half; round 3: a stand-alone `multi.ico` (48, 16 and 32 px, in that order) through LoadImage(IMAGE_ICON, LR_LOADFROMFILE) at 0x0 (the first entry), 32, 16, 18 and 40 px (closest size, the first on a tie): the colour of the entry Wine's CURSORICON_FindBestIcon picks |
| `xf.midi` (kind `win32`) | XF-3 | `rtfm-midi.exe`: a Standard MIDI File type 2 of two silent songs through the MCI sequencer command strings: number of tracks 2, length 750 ms, song lengths 250 and 500 ms (the tempo resets at song 2), song 2's position, `play from 0 wait` lasting the songs' length, `seek` into song 2 and its current track |
| `xf.avi` (kind `win32`) | XF-4 | `rtfm-avi.exe`: four layouts of the host corpus generator (`tests/host/win32/codecs/avi_layouts.py`): `rec ` lists with idx1, RIFF AVI + RIFF AVIX (OpenDML), six streams with duplicate strh/strf, JUNK and an absolute idx1, a 48-byte strh with an odd final chunk and no idx1; AVIFile stream count, every stream's length and every chunk's bytes |
| `xf.reg_cmdline` | XF-5 | round 3: the Windows 98 Registry Editor command line (`apps/regedit/cmdline.c`): a CiukiOS-text seed `[Desktop\AreaTestXF5\Source]` `probe = 1234` imported with `REGEDIT /S file`, exported with `REGEDIT /S /E file Desktop\AreaTestXF5` (the file holds `REGEDIT4` and `dword:000004d2`), deleted with `/D` (a second export finds no key: no file), imported back from the REGEDIT4 file and exported again byte-identical (`same:`); the scratch key (the user's own registry, Desktop root) is removed first and last |
| `w32.dialogs` (kind `win32`) | CD-9, CD-1 | `dialogs-exercise.exe` (src/probes/win32_dialogs): every standard control class in a DIALOGEX, its keyboard interface, a menu and a MessageBox through USER/GDI; exit code 0. First run outside QEMU: the fixture is "authored, unrun" in `tests/suites/f5-core.json` |

**Win32 fixtures (round 2, lead decision 4).** `scripts/win32/rtfm_fixture.py` builds one authored source
(`src/probes/win32_rtfm/exercise.c`, no CRT, GUI subsystem) five times; `builtins.py` stages the programs in
`/System/Win32/Fixtures` like `w32core.exe`. Each writes its sample files into a folder it creates under the Win32
temporary folder (`GetTempPath`, else `C:\WINDOWS\TEMP`; new files only, `CREATE_NEW`) and removes it whatever the
result; its exit code is the mask of the failed sub-checks (bit 31: no scratch folder), so `[win32] exit pid=<p>
code=<mask>` names them, and each failure also writes `[rtfm] FAIL <mode>.<n> step=<s>` to the inherited stderr. The
sample bytes are generated at build time; `tests/host/win32/test_rtfm_fixtures.py` checks every import against the
pinned Wine 10.0 spec widths and the production DLL sources, and reads the samples back with independent readers
(Pillow for BMP/ICO/CUR/PNG, an SMF reader written from the MIDI Association specification, the production `avi.c`
built natively). Round 2's finding (USER's `LoadImage(IMAGE_ICON, LR_LOADFROMFILE)` failed with ERROR_CALL_NOT_IMPLEMENTED) is fixed in
round 3: `sdk/win32/user32/icons.c` `u32_image_file` follows Wine 10.0 `dlls/user32/cursoricon.c`
CURSORICON_LoadFromFile (RIFF: an .ani; otherwise the icon directory, idType not checked; CURSORICON_FindBestIcon /
FindBestCursor over CURSORICON_GetFileEntry sizes, the depth closest to the display's or 1 with LR_MONOCHROME; cx = cy =
0 without LR_DEFAULTSIZE: the first entry; with it SM_CXICON/SM_CXCURSOR; a cursor's hot spot from the entry, even for
an .ico, as Wine's test_LoadImage expects of Windows), host test `test_icon_files` in `tests/host/win32/user32`, and
`xf.icons` now loads a stand-alone .ico too.

**Rows without a runtime check** (manifest `gap=`): FM-19
`needs_pointer_drag_input_is_keys_only` and FM-38 `needs_pointer_clicks_input_is_keys_only` (marquee, Shift+click on
Close and Ctrl+double-click need the mouse; AREATEST INPUT takes keys only, section 2, deliberately); FM-31
`destinations_outside_scratch_or_absent` (Send To writes into the user's Desktop or My Documents, or needs a floppy, a
mail client or a Briefcase); FM-33 `erases_the_inserted_disk` and FM-34 `erases_the_inserted_disks` (Format and Copy
Disk destroy the medium's contents: never on the owner's disks); FM-35 `ejects_media_a_person_must_reinsert`; FM-36
`needs_an_smb_server_on_the_network`; XF-6 `no_runtime_zip_consumer_on_image` (the inventory row: no runtime user of `libzip`).

**Sources.** Windows 98 Resource Kit (`build/rskt`): Appendix G "Shortcuts for Objects, Folders, and Windows Explorer"
(`wrkappg_1.htm`: CTRL+C, CTRL+X, CTRL+V, CTRL+Z Undo, CTRL+A Select All, F2 Rename, ALT+ENTER Display properties,
SHIFT+DELETE "Delete file immediately without putting it in Recycle Bin", BACKSPACE parent folder); Ch. 10 "Managing the
Recycle Bin to Free Disk Space" (`wrkc10_5.htm`: a deleted file is moved to the Recycle Bin; SHIFT avoids it) and
"Issues with Disks and File Systems" (`wrkc10_4.htm`: 8.3 aliases of long file names). The repository's own code for what each step drives: `apps/files/app.c` (menus,
`rename_commit`, `confirm_delete`, `properties`), `apps/files/recycle.inc` (`rb_delete_prompt`, `rb_policy_save`),
`apps/files/transfer_ui.h` (`Copying...`, `Confirm File Replace`), `apps/files/operations_ui.inc` (Copy To / Move To,
New), `apps/libdeskui/commdlg.c` (`du_folder_dialog`, tab order), `apps/libdeskui/menu.c` and `dialog.c` (access
keys), `apps/libdeskui/list.c` (type-ahead), `apps/libdeskui/textarea.c` (one undo level per typing run),
`apps/desktop/input.c` (`[desktop] window` record).
Round 2 (fixtures): Microsoft Learn, LoadImageA (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadimagea>),
GetIconInfo (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-geticoninfo>), GetDIBits
(<https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdibits>), bitmap header types and bitmap
compression (<https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-header-types>,
<https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-compression>), "Icons in Win32"
(<https://learn.microsoft.com/en-us/previous-versions/ms997538(v=msdn.10)>: ICONDIR, the CUR hotspot in the entry),
OPENFILENAMEA (<https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea>), CDN_INITDONE
(<https://learn.microsoft.com/en-us/windows/win32/dlgbox/cdn-initdone>), CDM_SETCONTROLTEXT
(<https://learn.microsoft.com/en-us/windows/win32/dlgbox/cdm-setcontroltext>), the MCI `status` command
(<https://learn.microsoft.com/en-us/windows/win32/multimedia/status>), AVIStreamRead
(<https://learn.microsoft.com/en-us/windows/win32/api/vfw/nf-vfw-avistreamread>); the MIDI Association Standard MIDI
Files specification (<https://midi.org/standard-midi-files-specification>, format 2: independent single-track
sequences); Wine 10.0 `dlls/comdlg32/filedlg.c` (CDN_INITDONE sent after the controls are filled; the file name is
edt1) and `dlls/comdlg32/tests/filedlg.c` (hooks that answer the dialog themselves); the repository's validation records
`docs/validation/fx-gap61-formats.md` and `fx-gap61-formats-xf3-xf4.md` for what the decoders accept.
Round 3: Wine 10.0 `dlls/user32/cursoricon.c` (CURSORICON_LoadFromFile, CURSORICON_FindBestIcon/FindBestCursor,
CURSORICON_GetFileEntry, get_png_info) and `dlls/user32/tests/cursoricon.c` (test_LoadImage: an .ico loaded as a cursor
keeps the entry's hot spot fields); for the Registry Editor command line, the Windows 98 Resource Kit ch. 31
"Importing and Exporting Registry Data" (`wrkc31_3.htm`: REGEDIT4 files, `REGEDIT /L:system /R:user filename`, the
`/C` caution) and appendix D's Msbatch.inf (`wrkappd_3.htm`: `regedit.exe /s "FileName.reg"` from RunOnce); Microsoft
TechNet "Reconstructing a Corrupted Registry" (<https://technet.microsoft.com/en-us/library/cc751047.aspx>: `/E filename
[regpath]`, `/C filename`, `/D regpath`); Microsoft KB 310516 (<https://support.microsoft.com/kb/310516>: `/s` shows no
messages); Wine 10.0 `programs/regedit/regedit.c` ProcessCmdLine (switch parsing).

**Round 3 verbs.** `run:<program>[ <argument>]` launches a program without a window as `open:` does (catalogue name,
`%S`) and waits up to 10 s for it to end (End Task and FAIL otherwise); it opens no session, so no window step may
follow it, and a script may consist of `run:` steps only. `contains:<rel>=<text>` holds when the file's first 64 KiB
contain the text; `same:<rel>=<rel>` when two files are equal byte for byte. In `mktext:` text, `\n` is a CR LF line
break and `\\` one backslash (any other backslash is itself, so registry paths need no escape). The C parser and its
Python mirror refuse the same malformed steps (`UiSessions.BAD`, `model_test.c test_ui`).
`xf.reg_cmdline` leaves the registry as it was when it passes; if it fails halfway, the scratch key
`Desktop\AreaTestXF5` can remain in the user's registry until the next run, whose first step deletes it.

## 11. Trial-machine checks of the upd12o defects (fx-t23verify, 2026-11-23)

**Why.** Directive [`fx-t23verify`](../directives/fx-t23verify.md): on upd12o `games.hl` reported a menu figure while
Half-Life crashed at New Game, and `games.q3.timedemo` did not prove that the desktop came back. Each check below proves
one fix of upd12p the way the owner uses the machine, with a pass rule read from records and a desktop screenshot after
it. Host evidence: `tests/host/test_area_selftest.py` (class `T23Verify`, plus the existing classes),
`tests/host/areatest/model_test.c` `test_t23verify`, `tests/host/areatest/shots_test.c` `test_screen_compare`.

**Lead procedure** (after deploying the image; nobody may use the machine meanwhile; the Half-Life CD in D: for
`games.hl.newgame`, then the Worms CD for `games.worms.match`, then the StarCraft CD for `inst.starcraft`):

```
python3 scripts/test/t23_games.py --host <ip> --games q3timedemo,q3keys,newfile,backspace   # no CD needed
python3 scripts/test/t23_games.py --host <ip> --games hlnew        # Half-Life CD in D:
python3 scripts/test/t23_games.py --host <ip> --games wormsmatch   # Worms Armageddon CD in D:
python3 scripts/test/t23_games.py --host <ip> --games installer    # StarCraft CD in D:, --sc-key <owner's key file>
python3 scripts/test/t23_games.py --host <ip> --games verify       # all seven at once (one CD only: the others SKIP cd_absent)
```

`verify` selects `games.q3.timedemo,games.q3.keys,games.hl.newgame,games.worms.match,desk.newfile,input.backspace,
inst.starcraft`; each name also works alone. The script's exit codes and output are section 9's.

| Check | What the driver does | Pass rule (records, figures) |
| --- | --- | --- |
| `games.q3.timedemo` | as section 9, plus a whole-screen picture of the desktop before the launch and after the game ended | `[win32] display lease=revoke pid=<pid> ... result=0` (expect `display lease=revoke pid=%PID% *result=0`); rejects `[display] revoke_failed step=` (fbdev.c) and `quarantined reason=stop_failed`; `desk_frames>0` (AREATEST STATS); **`desktop_garbage`** unless the after picture matches the before one (below); figures `revokes`, `revoke`, `desk_rows`, `desk_bands` |
| `games.q3.keys` | Alt+Tab once on the desktop (fx-q3keys' trigger), the user's `q3config.cfg` copied, the probe's exec file `areatest-keys.cfg` written into `demoq3`, Quake III started with `+set logfile 2 +exec areatest-keys.cfg +map q3dm1`; once the cgame VM is loaded: the control chord J+K+L, then Space, S, M, Tab, W each pressed and released and the probe chord J+K after each, all to the game's window (fx-q3tab: the launch's shown window that holds the focus, never its hidden console, `model.c` `at_game_window_pick`); quit; `q3config.cfg` put back byte for byte, the exec file removed | **Quake III's own key state**: the probe prints `Three keys down for a button!` once for the control (`probe_control=1`, else `probe_unproven`) and never after a tested key (`q3_key_stuck`, figure `stuck=<key>`); `[desktop] lease keys pid=<pid> ... released=0` (else `keys_released`; `keys_owed` counted); `[input] lease keys holder=<pid>` presses = releases and `held=0` (else `keys_unbalanced`); the lease revoke result=0; the Quake III rules of section 9 (3D frames, frame-rate floor); `q3config=restored` |
| `games.hl.newgame` | the launcher's menu as `games.hl` reaches it, N (&New Game), the skill dialog: E (&Easy; F, &Facile, when E did nothing: figure `skill_key`), the map for 120 s, a picture `play`, Esc, Q (`&Quit`), Enter on its confirmation | expects the `&New Game` button, the engine's window `title="Half-Life" class="Half-Life"` and `[gl] path=render3d phase=select`; rejects `[win32] crash`, `[win32] fpu-unmasked pid=<pid>`, Not Responding, `client_drop`, `desktop-connection-lost`, the software GL; **`play_s` >= 30** (`[3d] second pid=<pid>` records at 2 fps or more after the driver's `[areatest] phase games.hl.newgame play` mark, else `play_frames_low`); figure `cd_track`/`cd_path` from `[winmm] cdaudio ... track=<n>` (the record now names the track the play starts in) |
| `games.worms.match` | intro, Escape twice, the menu, the manifest's key route (`keys=`, `_` between chords), 45 s of match, picture `match`, quit; SKIP `cd_absent` (the CD prompt, section 9) | lease grant, first frame and revoke; rejects `wineddraw` (`ddraw.dll:wineddraw.dll-delayed`, `direct3d:proven-wineddraw`, `module=wineddraw.dll`) and `direct3d-client` (the pre-fx-wormsdd record), crash, Not Responding; **`play_s` >= 30** presented DirectDraw frames after the `play` mark (else `play_presents_low`) |
| `desk.newfile` (kind `desk`) | AREATEST DESKTOP action 1 (focus to the desktop, selection cleared, Shift+F10's menu), the access keys of `&New` and `&Text file` from the desktop's catalogue (English and Italian), the editor's state through DESKTOP action 0, typing `q n e w f x Backspace i l x Backspace e c h e c k` (with the kernel's TEXT), Enter, the renamed file deleted with `unlink` | the editor is on the file New made (`edit_on`, a name not in the folder before; else `editor_not_on_new_file`); the editor's text is `qnewfilecheck` plus the created extension (`typed`, else `typed_text_wrong`); after Enter that file exists and the created name is gone (`rename_not_applied`); expects `[desktop] label-edit begin` and `[desktop] storage-result kind=folder command=3`/`command=5 ... error=0` (DF_TEXT, DF_RENAME); `deleted=1` |
| `input.backspace` (kind `ui`) | opens `/System/Win32/Fixtures/rtfm-edit.exe` (a dialog with one EDIT, `src/probes/win32_rtfm` mode 6) and types `abcx`, Backspace, Ctrl+A, Shift+Home, Ctrl+C, End, Ctrl+V, NumLock, keypad 1 2 3, NumLock, Esc, Enter | `[win32] exit pid=<pid> code=00000000` and `[rtfm] edit text="abcabc123" esc=1`: Backspace erased (fx-bksp), Ctrl+A typed nothing (Windows 98's single-line EDIT selects nothing with it), Ctrl+C/Ctrl+V copied, the keypad typed digits with NumLock on, Esc reached the dialog as IDCANCEL exactly once |
| `inst.starcraft` | `D:\SETUP.EXE` (SKIP `cd_absent` without `D:\SETUP.EXE` and `D:\install.exe`; SKIP `cd_key_absent` without `/Documents/SelfTest/sckey.txt`), the licence (Alt+S, &Si; Alt+Y when S did nothing), the CD-key page (the key file's name, Tab, key; Enter), the install-directory dialog (figure `dir_title`, picture `directory`), 10 s for an `Error` window, then the installer is ended (nothing installed) | no MessageBox `exp1:` (`exp1_error`, figure `box`); figure `file_fails` = the slice's `[win32] file-fail` records (fx-scinst) |

**Keys as the keyboard types them.** The kernel sends, for a key press, the KEY event and then the US unshifted TEXT
character (`src/kernel/drivers/i8042.c` `key_emit`, `input_unshifted`); USER32 takes letters only from that TEXT
(`sdk/win32/user32/input.c`: `key_character` returns -2, "its TEXT event and the layout decide"). The driver's
`send_chords` now sends the same TEXT after every press through AREATEST INPUT (`a = CIUKI_INPUT_TEXT`, `b` = the
character, 1..127; `model.c at_kernel_text` is the kernel's table, compared entry by entry by the host test), so a Win32
edit receives what the keyboard gives it and the desktop's layout pass (`input.c`, fx-bksp) is exercised. A desktop older
than this refuses the TEXT with `-EINVAL`; the driver then stops sending it for the run.

**The desktop came back** (`shots.h` `at_screen_cmp`): both pictures are this writer's 24-bit BMPs of the whole screen.
A row is the same when 90 % of its pixels are equal (the clock, the driver's status line); the desktop is back when 85 %
of all rows are the same and 90 % of the top 24 rows and of the bottom 24 rows (CiukiOS's top bar and window list,
f2-81). A stale game frame, a wrong pitch, an unrestored mode (pictures of different sizes: figure `desk_size`) or a
missing bar fails. Every game check records the figures; the Quake III checks fail `desktop_garbage` on them; no picture
(no waiter, a refused capture) leaves `desk_cmp=no_shot` and no verdict.

**What is provable, and what is not.**
- Quake III's key state: Quake III prints no record of a key going up (`CL_ForwardCommandToServer` ignores `-`
  commands), and `+moveup` is no cvar. The probe uses the button's two key slots (`cl_input.c` `IN_KeyDown`): with
  every tested key and J, K, L bound to `+moveup`, J and K held after a tested key's release find a free slot each; if
  the tested key's release never reached Quake III its slot is still taken and the third key down prints `Three keys
  down for a button!` into `qconsole.log`. The control chord proves the 1.11 demo prints it (the GPL source is 1.32);
  without it the check fails `probe_unproven` rather than pass. Keys are pressed in a match because a key down during
  demo playback becomes Escape (`cl_keys.c`).
- The kernel's lease key record counts the physical keyboard only: the driver's keys enter at the desktop, so with
  nobody at the keyboard it reads 0/0; the desktop's record (`released`, `owed`) and the probe carry the proof.
- Worms Armageddon's front end has no documented keys-only route to a match (worms2d.info: 3.6.30.0 first made every
  front-end screen leave with Escape; 3.6.19.7 introduced replays, so `/play` is not available on the CD's 3.0). The
  route is therefore the manifest's `keys=` word, `28_28_28` (Enter three times) until the lead calibrates it on the
  trial machine from the `menu` and `match` pictures; `play_presents_low` names a route that did not reach a match.
- Half-Life's map name is not recorded (no record names it; `-condebug` would need the shortcut changed); "the first
  map loads" is the engine's window shown after the skill choice plus 30 rendered seconds at 2 fps or more.
- No Win16 program with an edit control ships on the image (only `/System/Win16/win16host.exe`), so `input.backspace`
  covers the Win32 half; the Win16 half needs an authored Win16 fixture and a 16-bit toolchain (a lead decision).
- The StarCraft CD key is the owner's: `t23_games.py --sc-key` copies the file (mode 600, never tracked) to the machine
  only when `installer` or `verify` is selected, the driver deletes it as soon as it has read it and clears its copy in
  memory, and the script removes it again after the run.

**Sources.** id Software, Quake III Arena GPL source (1.32, github.com/id-Software/Quake-III-Arena):
`code/client/cl_input.c` (`IN_KeyDown`: `Com_Printf ("Three keys down for a button!\n")` when both `down[]` slots are
taken; the repeating-key check; `IN_KeyUp` ignores a key up without its down), `code/client/cl_keys.c` (`CL_KeyEvent`:
key-up commands of `+` bindings run even in console and menu mode; a key down below 128 during demo playback becomes
`K_ESCAPE`; `Key_SetBinding` sets `cvar_modifiedFlags |= CVAR_ARCHIVE`), `code/qcommon/common.c`
(`Com_WriteConfiguration` from `Com_Frame` writes `q3config.cfg` after a binding changed), `code/qcommon/cmd.c`
(`Cmd_Exec_f` reads through the search path; a restricted demo still loads loose `.cfg`), `code/client/cl_main.c`
(`CL_ForwardCommandToServer`), `code/server/sv_ccmds.c` (`map`). Worms Armageddon: worms2d.info "Command-line options",
"Replay file" and the ReadMe's 3.6.19.7/3.6.30.0/3.6.31.0 update notes (Wayback copies). Windows 98 Resource Kit
(`build/rskt`): Appendix G "Shortcuts for Objects, Folders, and Windows Explorer" (`wrkappg_1.htm`: SHIFT+F10 "Display
pop-up menu", F2 Rename, ESC Cancel), "General Keyboard-only Commands" (`wrkappg_2.htm`: ALT+TAB; CTRL+ESC, ESC then
TAB "to go to desktop" and SHIFT+F10 for its context menu), "Microsoft Natural Keyboard Keys" (`wrkappg_4.htm`:
Application key or SHIFT+F10), "Accessibility Shortcuts" (`wrkappg_3.htm`: NUM LOCK held five seconds toggles
ToggleKeys, which the driver's 40 ms press never reaches). Microsoft Learn: DialogBoxIndirectParamA, DLGTEMPLATE,
DLGITEMTEMPLATE, "Dialog Box Keyboard Interface" (ESC is IDCANCEL, ENTER the default push button), "Using Keyboard
Input" (TranslateMessage and WM_CHAR for BACKSPACE). The repository's records: `docs/validation/fx-q3keys.md`,
`fx-hlnew.md`, `fx-wormsdd.md`, `fx-bksp.md`, `fx-scinst.md`, `tests/suites/acc-hl.json` (`&Easy` 26, `&Medium` 32 of
dialog #199, the engine window's class) and `acc-starcraft.json` (the installer's pages).

## 12. Core/network/system runtime recipes (fx-cxrtstnw)

The seven `cx.` checks, their positive predicates, safety rules and remaining
44 gaps are specified in [fx-cxrtstnw](../validation/fx-cxrtstnw.md). Run them
alone with `ciuki-areatest run only=cx.`. They cover optional mounted floppy
and NTFS scratch copies, current boot-log reading, ACM/VfW decoding, both
Winsock DLLs over loopback, TrueType/raster/fallback/symbol rendering and both
Windows script engines. Check availability and runtime PASS remain separate.

Two additions to the existing UI grammar: `media:floppy` / `media:ntfs` must
be the first step and select an exclusively created scratch directory on an
already mounted secondary volume (absent/unwritable: SKIP with a reason).
The mount generation is checked before each step and during cleanup, so a
replacement volume is never cleaned. No driver load, format, eject or mount
operation is sent. `mktext` decodes `\q` to a quote for VBScript strings;
raw quotes in the manifest still fail. The corresponding C and Python
parsers and transport tests exercise these rules. Cleanup failures fail the
media check; the Win32 fixtures also report cleanup failure in exit bit 30.

## 13. Observed window, keyboard, clipboard and DOS operations (fx-cxrtw32dos)

Run only these checks with `ciuki-areatest run only=cxwm.,cxkb.,cxcb.,cxdos.`.
The manifest is the check list; `docs/validation/fx-cxrtw32dos.md` records the
research and host-only qualification limits. No inventory status becomes
`done (runtime)` until the lead reviews the image's runtime report.

The existing `ui` kind gains these steps (C and Python parsers agree):

| Step | Observation |
| --- | --- |
| `remember` | Saves this session window's current outer rectangle; reset by each `open` |
| `state:focused`, `unfocused`, `minimized`, `normal`, `maximized`, `topmost`, `notopmost`, `blocked`, `unblocked` | Polls the desktop's actual window flags for up to 10 seconds, without activating or restoring the window |
| `state:restored`, `moved`, `resized` | Compares the actual rectangle with `remember`; restored requires all four coordinates and normal state, moved preserves size, resized changes size; missing geometry never passes |
| `ended` | Waits for the window and the launched process to end, without requesting End Task; a timeout fails and normal cleanup follows |
| `clipempty` | Before opening any session, locks and queries the shared clipboard; skips with `clipboard_not_empty` if any format is present, including a delayed one |
| `cliptext:<text>` | Reads back exact UTF-8 text through the native shared clipboard; requires `clipempty` |

The desktop's existing 60-byte WINDOW answer retains its layout and appends
three flag bits: MAXIMIZED (16), TOPMOST (32), BLOCKED (64: the same modal
target calculation that actually routes input). The ABI oracle pins each.
A geometry comparison never accepts a minimized/maximized rectangle as a
restored one. `cxwm.modal` observes both blocking and unblocking and requires
an owned dialog's shown record. `cxkb.tabs` requires Files' actual property
page callback records (`[files] property-tab pid= page= count=`) for page 1
and page 0, after Ctrl+Tab and Ctrl+Shift+Tab respectively. No property is
applied. Window menu labels use the session's translated catalogue; Close
uses C, verified for both English Close and Italian Chiudi.

Clipboard checks start only with an empty clipboard and clear their own data
on every exit, including failed steps (cleanup failure fails the check).
They do not attempt to replace an owner's callback-based clipboard with a
text snapshot. `cxcb.edit` reads back Copy and Cut, then verifies the saved
scratch file after Paste. `cxcb.interchange` copies native text into an
independent Win32 EDIT, observes that fixture's text verdict and its exit,
reads its independently copied reply, and pastes/saves it in CiukNote.
`rtfm-cliptext.exe` is built and staged by the existing RTFM fixture builder.
It has the same timed dialog infrastructure as `rtfm-edit.exe`, with no
controller handshake. Ui-launched CiukNote uses `--areatest` to suppress
scratch-file additions to the user's Recent Documents; normal editing,
window creation and input remain the production paths.

`cxdos.memory` runs `AREAMEM.COM` through the existing `dos` kind. It maps,
writes, reads, unmaps and frees one EMS page; allocates 1 KiB of XMS, moves a
four-byte canary out and back and frees it; allocates, writes/reads and frees
a 16-paragraph UMB; enters 16-bit DPMI, allocates DOS memory and compares a
canary through its selector and a segment-to-descriptor alias, then frees
the memory and terminates. The alias belongs to the DPMI host and is not
illegally freed by the client. The existing low-rate `[dosproof]` logger
recognizes `AREAMEM PASS`/`FAIL` even on quiet boots; verbose guest records
alone would require an L boot. Missing PASS or any FAIL fails the check.
Nothing changes memory limits or touches a disk file inside DOS.

At round 1, these paths retained concrete gaps (section 14 supersedes the
infrastructure limitations below) instead of acquiring a PASS from a
launch-only test: pointer drag/drop, tooltip hovers and tray clicks (INPUT
accepts keys only); trusted secure attention (kernel boundary); DOS-mode
restart; real printing; user-wide arrangement/accessibility changes; and
paths that currently lack an independent safe fixture or observation.
The manifest names each remaining fixture/observer requirement. In
particular MDI, full clipboard-format coverage and DOS LFN/CD/mouse effects
are not inferred from the new representative checks. Keyboard window-menu
routes exercise maximize and close; pointer button/double-click routes
still need separate qualification.

## 14. Pointer and shared runtime fixtures (fx-cxrtstnw round 2, 2026-11-24)

The lead's amendment accepts step 0 and permits the sandbox host gates with
`ASAN_OPTIONS=detect_leaks=0`; ASan and UBSan remain enabled. This section
supersedes the keys-only infrastructure limits in sections 10–13. The
validation record is [fx-cxrtstnw](../validation/fx-cxrtstnw.md); the manifest
is authoritative. Run this round's recipes with `ciuki-areatest run only=cx2.`.
These are authored checks, pending the lead's image/runtime qualification.

`pointer:<action>,<target>` uses move, click, double, right, drag, rdrag or
hover. Client targets take x,y; toolkit widget targets take a signed widget
ID; drags take dx,dy; hover takes 100–10000 ms. Targets are resolved from
current window/taskbar/tray geometry, including display and toolkit DPI.
The desktop injects ABSOLUTE and BUTTON events into `desk_input`, accounting
for swapped physical buttons, and ordinary hit testing, focus, capture and
accessibility filters apply. It does not invoke a target's command handler.
The pointer runner releases buttons on failed input, cancellation and cleanup.
`anchor:<selected-name>` and `dropto:left|right,<selected-name>` resolve Files'
actual selected list rows. Their observations accept only the check's scratch
folder and PID. Toolkit observations contain geometry, disabled bits and
help/tooltip visibility, without labels or document text. Both record types
use checksums and a monotonic creation epoch to reject stale PID-reuse files.
Files/toolkit exclusively create their records and remove them on normal exit.
After abnormal termination, the driver removes only records whose PID,
creation epoch and checksum prove they belong to that launch; collisions
remain untouched. A failed fixture cleanup stops the driver.

The append-only AREATEST operations are POINTER=11, TARGET=12, OBSERVE=13,
RELOAD=14 and SCOPE=15. Each retains the existing self-test client gate;
`tests/host/abi_layout_test.c` pins the constants. The 60-byte WINDOW reply
is unchanged. OBSERVE reads Start state, taskbar keyboard focus, current
cursor, actual tooltips, attention, arrangement geometry, clipboard owner/PID
and format IDs, wallpaper and accessibility state. Clipboard observation
never renders a delayed format. RELOAD requests the ordinary settings reload,
and can poll the actual writer/pending-reload state. SCOPE filters ordinary
arrange/minimize operations to explicitly claimed fixture windows, then
restores the complete prior Undo record, including on driver disconnect.

`settings:save/access/restore` uses an exact-byte/mode snapshot, including
absence, a bounded 64 KiB read and exclusive temporary-file publication.
Accessibility starts from disabled features with hotkeys enabled and
confirmation off, then exercises the real five-shift/eight-second-shift/
five-second-NumLock/chord paths. Wallpaper recipes browse an authored 2×2 BMP
through Control Panel and apply Center, Tile, Stretch and Pattern. Restoration
waits for the real settings writer, precedes potentially slow fixture cleanup,
and requests an ordinary reload. A failed rollback fails the check and stops
the driver. A desktop/kernel crash or forced process kill has no recovery
journal; those destructive paths are excluded from these recipes.

The existing Win32 fixture build/staging loop adds modes 11–14: MDI (two
children and another top-level window), v1 notification icon/callback/menu,
multi-format/delayed clipboard producer, and GDI printing. The interactive
fixtures have a 45-second self-timeout and zero-exit/event predicates. The
clipboard fixture provides text, Unicode, OEM, locale, DIB, bitmap, palette,
metafile, HDROP, private and registered formats; native readback verifies
OEM and DIB bytes and the complete format list. This does not claim a
byte-level oracle for every format. `clipimage` checks PrintScreen and
Alt+PrintScreen bitmap dimensions against actual screen/window geometry.

`fixture:pif` exports the production PIF codec's authored memory/font/QuickEdit
profile; DOS Box uses a private settings directory for this check. The recipe
observes all property pages and the existing effective launch-limit record;
it does not change VM memory limits or claim a guest mouse/LPT proof.
`printqueue:prepare/drivers/drain` creates exactly three scratch file printers
(Text, PostScript, PCL), submits actual native/Win32 jobs and drains them with
the production worker. Native application flags and the Win32 process-local
root select only `/Documents/SelfTest/AreaTest/Print`. Installed defaults,
WIN.INI synchronization and the installed spooler are excluded by that exact
root. The test queue is removed with the scratch tree. No physical printer
is contacted. All-app/browser printing and the kernel DOS LPT capture path
still need their own recipes/isolation.

The manifest capacity is 256 checks (previously full at 192); C and Python
reject overflow consistently. This is test-manifest storage, not a change
to an OS memory limit. Remaining missing workflows keep concrete `gap=`
reasons. Their infrastructure is not described as impossible or as finished.

## 15. Remaining observable recipes (fx-cxrtstnw round 3, 2026-11-24)

`ciuki-areatest run only=cx3.` selects 18 additional checks for WM-5, WM-7,
KB-11, DT-1, DD-4, FM-19, FM-38 and PR-4. All earlier checks remain. The
manifest has 239 checks and 283 checked inventory rows; qualification on an
integrated image still belongs to the lead. The round 3 report at
`build/codex/cxrtstnw-report.md` lists each check and every remaining blocker.
The primary-source comparison is in [validation](../validation/fx-cxrtstnw.md).

The existing `ui` kind gains these private steps:

| Step | Operation / positive observation |
| --- | --- |
| `state:sized-n/ne/e/se/s/sw/w/nw` | Requires `remember`; only the named edges move and the opposite edges stay fixed. A moved, minimized or maximized window cannot pass. |
| `watch:help/files/control`, `adopt:help/files/control` | Snapshots existing window IDs before the real input; adopts only a new window with the exact catalogue executable path, waits for its rendered/settled frame and retains the original window for cleanup. Existing Help makes the F1 recipe skip before sending input. Watching Files requires a fixture scope. Network tray activation adopts its new Control Panel window. |
| `use:<0..3>` | Switches to one of this check's retained live windows, including after closing the current session; PID/window identity is checked, dialog/geometry/observation context resets. |
| `allended` | Observes that all retained processes/windows ended, without requesting their termination. Used after Shift-close to prove the parent closed. |
| `selected:<count>`, `marquee:all` | Reads Files' actual selection count; marquee drags from blank space to the list's opposite corner. It refuses lists above 32 items or without visible blank space. The recipes exercise Icons, List and Details. |
| `modifiers:ctrl/shift/ctrl+shift/none` | Holds/releases ordinary desktop keys across a pointer gesture. Cleanup releases them, including after failure/cancellation. |
| `dragto:<selected-folder>`, `dragend` | Uses the remembered source point and the selected destination's live geometry, leaving the left button held for feedback observations. Release uses ordinary input. Every failed intermediate drag releases the button. |
| `filesview:remember/scrolled/highlight` | Reads real Files scroll offsets and its highlighted drop row. Scrolling must differ from a saved observation of the same session. |
| `fixture:list` | Creates 60 authored scratch files for actual drag-edge scrolling. |
| `pointer:click,close`, `pointer:hover,listbottom,<ms>` | Resolves the actual caption Close box / the current Files list's bottom edge. Both feed the same pointer path as the other targets. |

The versioned/checksummed Files observation adds list bounds, loading readiness,
selection/total counts, scroll offsets and drop highlight. A loading record,
an old record size/magic, another PID/launch epoch or an outside-scratch path
cannot supply a positive observation. No public SDK record or opcode changes.
The desktop observes natural two-window placement, actual client tracking
limits, the four system icon kinds with nonblank renderer rasters, and live
drag-image bounds/effect/cursor. A window target covered at its resolved point
by another window is refused before injecting a click/resize/close.
Accessibility fields have a separate short
reply so a long general observation cannot truncate them.

The authored `rtfm-sizing.exe` supplies both tracking bounds through
WM_GETMINMAXINFO and independently requires GetWindowRect to reach the two
requested outer sizes. The border/corner recipes also require their live
resize cursors. F1 requires both the new Help window's first frame and Help's
successful `ciuknote` topic record; Shift+F1 separately requires the clicked
control's actual What's This visibility.

Ctrl-double-click's new Files process inherits the private Undo argument
only from a scoped fixture window opening the exact scratch subtree. The
ordinary Shift-close ancestor walk is limited to that scope for a scoped
source, preserving an owner's open ancestor folder. Host replay covers that
launch argument and the owner's untouched window. Files fixture navigation
validates its in-memory views/history but suppresses their profile publication;
a host test changes the fixture's view state and verifies the owner's record
byte for byte. A release, observer cleanup
or scope rollback failure stops the driver after cleanup.

The five printing recipes open Page Setup, cancel it, submit Print, drain the
existing scratch spooler and inspect its output: text markers for CiukNote/
WordPad, authored blue/white pixel bytes for Paint/Imaging and actual raster
ink for NetSurf. NetSurf receives the same strictly validated process-local
queue argument and an independent scratch browser profile. Paint's fixture
session avoids settings/MRU migration and profile-directory creation; WordPad
does not add scratch files to Recent Documents or create its Outgoing folder;
CiukNote's fixture session also skips legacy font-setting migration.
Installed queues and settings
are not destinations of these recipes.

Desktop layout/selection rollback, isolated desktop/Bin/printer drop endpoints,
two-volume scratch transactions, native/WM_DROPFILES receivers, a deny-delete
source fixture and DOS guest observations remain concrete missing facilities;
the new input/observers do not establish those complete rows. The manifest
keeps their reasons, alongside disruptive operations and unavailable devices.

## 16. Focused W32 witnesses and ZIP staging (fx-cxw32zip)

The eight `cx4.*` checks add loader resolution, typed CUI input/output,
list-view/Rich Edit/path samples, COM ShellLink persistence, the existing
Win16 CRT fixture, an isolated real crash/Details transaction, and two ZIP
stage/run paths. Existing dialog, file-dialog, clipboard and tray checks also
map to W32-3/W32-9; the Win32 tray fixture now observes Alt+Tab and task-button
minimize/restore. These are bounded samples, not whole-provider conformance
or original-application qualification. Inventory status stays unchanged.

`fixture:zip` copies the shipped authored `area-stage.zip` exclusively into
scratch. The folder recipe observes the archive's read-only Open prompt,
uses Extract All into a new folder, closes Files and runs the extracted PE.
The command recipe uses `files --extract-zip`, runs the same PE and requires
an existing-destination rejection on the second extraction. Both require
`ran.txt=Stage42`; simply listing/extracting an archive cannot pass.

The fault sample's claimed self-test scope routes its real formatted report
to scratch, preserving the owner's crash history. Private observations
`fault=1`/`details=1` bind the dialog to the selected window's process;
observer subtype 9 publishes pending scratch crash writes. The driver drains
these before removing or reusing scratch; a timeout fails and stops cleanup.
CUI log predicates use the PE launch PID while window/input operations keep
the Terminal window PID. None of this extends the public SDK/ABI.

See [the row/check/record mapping and guest handoff](../validation/fx-cxw32zip.md)
for exact samples, cleanup rules and the remaining OLE/control, Win16,
shortcut UI, WM_DROPFILES and installer qualifications.

## 17. A whole run on the trial machine (fx-areafix, 2026-12-19)

Validation record and sources: [fx-areafix.md](../validation/fx-areafix.md).

- **Display required.** While a run is active (the desktop started it and it is running, or a
  self-test client is connected: `areatest_desk.c` `desk_areatest_active`) the idle monitor-off
  timer does not fire, as `SetThreadExecutionState(ES_DISPLAY_REQUIRED | ES_CONTINUOUS)` keeps the
  display on in Windows (`client.c` `saver_display_required`). As in Windows the screen saver is
  not blocked by that state, but every request of the driver is activity: it restarts the idle
  time and, if the saver runs or the monitor sleeps (the idle timer before the run, or a program's
  `SC_MONITORPOWER`), wakes the display before acting (`desk_saver_display_required`, log
  `[desktop] saver wake source=selftest`). A run starting with the monitor off wakes it at start.
  The driver's key presses are therefore not consumed as the wake.
- **A wake that still eats a key.** If the wake failed (the DPMS driver busy) the INPUT event is
  the wake, reaches no program and the desktop releases every held key (`desk_saver_input`
  RESYNC). INPUT's reply payload says so (`DESK_AT_INPUT_CONSUMED`); the driver presses the chord
  again from its first key, at most twice, without sending an unmatched release (a Win key-up alone
  opens the Start menu), and records the figure `woke=<n>`.
- **Monitor asleep.** The panel capture returns `CIUKI_DISPLAY_CAPTURE_ASLEEP` (ENXIO) when the
  framebuffer is withdrawn because the monitor sleeps (`display_present.c`), not ENODEV;
  `ciuki-screenshot` prints "monitor asleep (power saving)" (Italian catalogue too) and the driver
  records `shot_error=monitor_asleep`, which `area_selftest.py summary` lists.
- **Origin of a self-test launch.** Every PE launch that records an origin (not only AutoPlay)
  marks the launch in flight; a Win32 transport accepted for a PID without a record owes its
  origin (`launch_origin_pending`) and is not taken as `DESK_LAUNCH_SHELL` until the launcher has
  recorded it (`win32_native.c` `launch_pid_pending`). The self-test gate also re-reads the live
  record of a Win32 client still marked SHELL. Under a user's session the driver may still end or
  release what it started (End Task/terminate of its own process, key and button releases, its own
  window's query, its crash-writer drain and scope end); everything else is refused, and each
  refusal is logged once with its reason: `[desktop] areatest refused what=<request> reason=<r>
  pid=<p> origin=<o> pending=<0|1> target=<t>` (repeats are counted, `repeated=<n>`).
- **Resident Files.** AREATEST WINDOW flags `DESK_AT_WINDOW_RESIDENT` for a window of the
  session's resident Files host; closing such a window waits for the window only (figure
  `resident=1`), as a Windows 98 folder window closes while Explorer's process stays.
- **Shared Start menu icons.** The census row carries a 9th field, the FNV-1a of the icon location
  the shell's file-icon cache drew the entry from (`"<file>,<index>"`, `du_file_icon_location`;
  0 when none is known). Two entries with the same pixels and the same nonzero location are
  `shared` (figure `shared_icons`), not duplicates: a shortcut without its own IconLocation shows
  its target's icon with the link overlay (Microsoft, *Shell Links*, "Shortcut icons"), so two
  shortcuts to one program show one picture on Windows 98 too. Same pixels from different
  locations still fail `icons_not_distinct`.
