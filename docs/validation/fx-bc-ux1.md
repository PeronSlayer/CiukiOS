# fx-bc-ux1: shell rows SM-1, SM-5, SM-6, KB-12, DT-1, DT-7, WM-22, BT-14, BT-9, SY-14

Lane `ux1` of `docs/directives/fx-bc-round7.md` (rules of `docs/directives/fx-bc.md`).
Host evidence only: no QEMU, image build or hardware run belongs to this record.

## Sources

- Windows 98 Resource Kit (owner's extraction, `build/rskt`, read in place):
  - `wrkc27_2.htm`, "Using Windows Update": Windows Update "scans your system, generates a list
    of items that can be updated, and then installs the files for the items you choose to update";
    it is reached by "Click Start, and then click Windows Update" or "Click Start, point to Settings,
    and then click Windows Update"; updates "can be uninstalled using the Restore page"; existing files
    "are automatically backed up before the new ones are installed".
  - `wrkc27_2.htm`, Maintenance Wizard: "You can also launch Maintenance Wizard from the Welcome to
    Windows 98 screen".
  - `wrkappi_1.htm`: Welcome to Windows 98 "appears automatically when you install Windows 98" and is
    reopened from Programs > Accessories > System Tools > Welcome to Windows; "For the latest device
    drivers and operating system software updates, you can access the Windows Update site by clicking
    Windows Update on the Start menu".
  - `wrkappd_3.htm`, `[Registry.Welcome]`: the screen is started by the Run value `Welcome`
    (`HKLM\Software\Microsoft\Windows\CurrentVersion\Run`); deleting it disables the screen.
  - `wrkc03_2.htm`, Table 3.7: setup scripts can suppress the Welcome screen and its Register Now option.
  - `wrkc08_7.htm`: the Disable Windows Update and Override policies.
  - `wrkc05_6.htm` and Appendix B: Startup Disk contents (boot menu with and without CD-ROM support).
- Windows 98 Getting Started Guide, chapter 3, "Welcome to Windows 98"
  (<https://learn.microsoft.com/en-us/previous-versions/cc750185(v=technet.10)>): the four items
  Register Now, Connect to the Internet, Discover Windows 98 (tours of "essential computer skills,
  Windows 98 basics and features, and additional resources") and Maintain Your Computer ("make your
  programs run faster, check your hard disk for problems, free up hard disk space, and schedule regular
  maintenance tasks"); the My Computer, Network Neighborhood and Find descriptions.
- Microsoft KB 192399, "Unable to Disable the Welcome To Windows 98 Dialog Box"
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/192/399.HTM>): the check box
  "Show this screen each time Windows 98 starts".
- `docs/design/ciukios-update.md` (fx-ota): the `.cup` container and manifest (3.1, 3.2), staging (4),
  apply and rollback (6), `ciuki-update` (7) and the drop folder `/Documents/Updates` (8).
- `docs/design/registry-contract.md`: the Desktop root binds to the user's profile; machine roots are
  written by administrators through the broker.

## Decisions

1. **SY-14, SM-1, SM-5: CiukiOS Update.** Windows Update was a web catalogue; CiukiOS maps it to its
   own signed packages. `/Programs/update` (`apps/accessories/update_*.c`) shows the installation's
   identity, generation and update state, lists the `.cup` packages of `/Documents/Updates`, of the
   removable drives on request (Check Removable Disks, so a floppy or CD spins only when asked) and of
   any file chosen with Browse. It reads the header and the manifest only to describe and classify a
   package (Ready to install when `base_identity` is the installed identity, Installed, Installs at the
   next restart, For another version, Needs a newer agent for `cup>2`, invalid); it never trusts them:
   Install calls `CIUKI_UPDATE_STAGE`, where the kernel verifies the signature and every hash and
   refuses a non-administrator (`EPERM`, shown as "Only an administrator ..."). After staging it asks
   "Restart now?"; the restart is the desktop's orderly one (`want_power=1`, programs may veto), the
   same as the update notification's Restart now, requested with a `DESK_LAUNCH` of `restart` that
   the desktop admits from the `update` program only (`desk_update_restart`). Confirm, Cancel Update
   and Restore Previous Version (the Restore page) call `CONFIRM`, `CANCEL` and `ROLLBACK`. The console
   command `/WINDOWS/COMMAND/ciuki-update` stays for scripts and SSH. The Start menu shows
   "CiukiOS Update" at the top with its separator, below any pinned items, and Settings shows
   "CiukiOS Update..." after Folder Options, both only when the program is installed. Active Desktop
   in Settings stays excluded with DT-10.
2. **BT-14: Welcome to CiukiOS.** `/Programs/welcome` (System Tools, Run `welcome`) has three items
   (the fourth, Register Now, was removed by fx-noregister: see the amendment at the end),
   a description of the item under the pointer or focus, and "Show this screen each time CiukiOS
   starts". CiukiOS naming: System Properties > General shows "Registered to:" from the Desktop root
   (`Desktop\Registration`) when it holds an owner. Connect to the Internet opens Internet Properties; Discover
   CiukiOS is a six-page tour in the window; Maintain Your Computer opens the Maintenance Wizard
   (`schedtask --maintenance`, new `stui_open_maintenance`). The desktop admits only these two launch
   requests from `welcome` (`desk_welcome_launch`) and forwards `--maintenance` to schedtask
   (`desk_welcome_argument`). Startup: the startup worker reads `Desktop\Welcome\Show` (absent = shown,
   as the Run value exists after Setup) and the desktop opens Welcome with the other startup programs;
   Shift and test/gate boots skip both, as they skip the startup group.
3. **DT-7: system-icon menus.** My Computer: Open, Explore, Find..., Map Network Drive...,
   Disconnect Network Drive...; Network Neighborhood: Open, Explore, Find Computer..., the same drive
   commands; Recycle Bin: Open, Explore, Empty Recycle Bin; My Documents: Open, Explore. Explore is the
   two-pane Files window (`files --explore <object>`), as Windows Explorer; Files takes `--map-drive`
   and `--disconnect-drive` and opens its existing Map/Disconnect dialogs once the folder is loaded.
   File and folder icons already had the full menu (G8/G18, FM-31 Send To with Mail and Briefcase).
4. **KB-12.** Windows+E now opens the two-pane Explorer on My Computer (was the single-pane folder);
   every other chord was already routed and tested, Windows+Ctrl+F opens Find Computer (fx-bc-fm2).
5. **SM-6, DT-1.** Find > Computer is the nw2/nw3 browser search (`files computer:`) and Network
   Neighborhood is on the desktop (nw2): the rows only lacked reconciliation. The optional icons
   (Internet Explorer, Outlook Express, My Briefcase) are optional in Windows 98 too; My Briefcase is a
   program in Accessories.
6. **WM-22.** A launched native window now shows its frame at once with the client area erased to the
   window colour until the program's first frame arrives, as Windows 98 erases a new window's
   background before the program paints; before, the compositor showed the uninitialised shared
   surface for as long as the first paint took (NetSurf: `paint_ms=4013` in
   `fx-launch-latency-2026-10-25.md`). The first DAMAGE redraws the whole content. The AppStarting
   pointer (`input.c`) already runs from the click to the first frame.
7. **BT-9.** The Startup Disk is created from Add/Remove Programs > Startup Disk (CP-3, fx-bc-cp: unified
   CiukiDOS kernel, CD menu, FDISK/FORMAT/SYS/CHKDSK/DOSFSCK, verified writer). Booting it on a BIOS
   remains lead qualification.
8. **ABI.** No `abi.h` record or protocol message was added: the restart and Welcome requests reuse
   `DESK_LAUNCH`, `welcome_policy.h` is desktop-private, so no ABI oracle rows are needed.

9. **Scripted pointer cases.** Windows Update's row moves Programs 38 px down (one 30 px row and the
   8 px separator). `tests/host/desktop/shell_menu.py` models it (`UPDATE_ROWS`) and
   `--regenerate` rewrote the launch paths of `tests/suites/f2-desktop.json` and
   `tests/suites/f1-usb.json` (only the y move onto Programs and the move after the launch click; the
   pre-existing non-canonical case line of `f2-desktop.json` was kept byte for byte). The host replays
   (`test_desktop.AppCaseReplayTests`) pass on the regenerated cases; the USB slow-poll replay now sees
   37 motion reports instead of 36 for the longer path.

## Host evidence

- `tests/host/desktop/update_test.c` (`test_accessories.AccessoriesTests.test_update`): header and
  manifest parsing, six malformed packages refused, classification, folder scan order, Browse,
  Install with restart prompt, administrator refusal, Cancel, Confirm, Restore; four frames.
- `tests/host/desktop/welcome_test.c` (`test_welcome`): the launch policy, the three items, the focus
  description, the six-page tour, the Show setting persisted and reread; three frames.
- `tests/host/desktop/taskbar_test.c` (`ux1_shell`): CiukiOS Update at the top of Start and in Settings
  only when installed, Windows+E Explorer, the My Computer and Recycle Bin menus with their launches,
  and the erased client area replaced by the first frame (both frames equal to a full redraw).
- `tests/host/desktop/startup_test.c`: Welcome follows the Show value (absent = shown, cleared = not
  taken) and is taken once.
- On the old code the new tests fail: the programs, `desk_welcome_launch`, `desk_startup_welcome_take`
  and the menu items do not exist, and Windows+E launched `files Computer`.

Frames reviewed through the real toolkit (`CIUKI_FONT_REVIEW`): `update-empty`, `update-ready`,
`update-admin`, `update-staged`, `welcome-home`, `welcome-tour` (`welcome-register` existed until fx-noregister).

## Round 2 (2026-11-11): every Start-menu path, desktop host suites

### Sources

- Windows 98 Resource Kit, Appendix G (`wrkappg_1.htm`), the keyboard table: "CTRL+ESC: Access Start
  button in taskbar"; an underlined letter chooses the corresponding command. Scripted keyboard paths
  therefore reach Start-menu entries by access key, never by counting rows.
- `apps/desktop/shell.c`: `toggle_start` opens the keyboard Start menu with its first row selected
  (`hot = 0`), now CiukiOS Update; `menu_letter` runs a unique access key (a submenu opens with its first
  row selected) and, in a menu without a matching access key, moves to the next item starting with
  the letter. The Programs submenu box is top-aligned with Programs (`SH_MENU_PROGRAMS`).
- `apps/desktop/notify_center.h` (`nc_deadline`, fx-notify a596c3971): a panel inside its 150 ms
  slide-in asks for a frame every 8 ms; the legacy `d->sh.notification` mirror schedules nothing.
- `scripts/test/run.py` `desktop_portrait_model`: the evidence model of the C2 Start pill (fx-t31-ui,
  18 px portrait, exact cells only inside the medallion's circular mask).

### Decisions

10. **Every Start-menu pointer path, in every suite.** `shell_menu.start_menu_cases()` lists every case
    of `tests/suites/*.json` whose pointer clicks the Ciuki button. Besides the seven round-1 targets it
    found two more: `usb-wheel-uhci` (`f1-usb.json`, launches the demo) and
    `files-usb-transfer-qemu-t23` (`f2-desktop.json`, launches Files). Both still clicked the old
    Programs row (y 50), which is now CiukiOS Update: the host replay of the old wheel path launches
    `update` (`PROC name=update`) and stops at shell stage 1. Both are now regenerator targets
    (`TARGETS`, and Files' first click as an anchor) and their paths were rewritten by `--regenerate`
    (Start centred at x 46, Programs at y 88, the program row as in `usb-input-uhci` and
    `files-qemu-t23`; every pointer position after the launch is unchanged).
11. **The regenerator keeps each suite's layout.** It rewrites only the changed relative-move values
    in the suite text (`rewrite_values`), so the compact batches of `files-usb-transfer-qemu-t23` stay
    as written instead of a 7000-line reformat; it counts only left-button presses as clicks (wheel
    pulses are no clicks); it also rewrites untracked scratch suites `tests/suites/zz-*.json` when
    present. No `zz-ui.json` exists in this worktree or in the main checkout (removed in 0aa9757ac;
    scratch suites stay untracked), so there was nothing to regenerate: a lead copy is rewritten by
    `python3 tests/host/desktop/shell_menu.py --regenerate`.
12. **Keyboard paths.** No acceptance, security, LAN, DOS-calibration or DOS-game step counts rows
    after Ctrl+Esc or the Windows key: all use access keys (P, G, U, L, S), which CiukiOS Update (no
    access key) does not take. The two QEMU probes that did count were fixed:
    `scripts/test/netsurf_probe.py` opened Programs with Right (now P: Right on CiukiOS Update does
    nothing) and clicked y 90 (now 128, the NetSurf row of the moved submenu);
    `scripts/test/control_display_probe.py` used Down, Down, Right and pointer coordinates (already
    stale since Favorites) and now uses Windows key, S, A, Right, Enter (Settings > Appearance >
    Display).
13. **Control Panel on host harnesses.** Round 1's `registration_load` (System > General "Registered
    to:") called libreg unconditionally; host harnesses link `apps/control/main.c` without libreg, so
    `test_control_jobs` no longer linked. It is now `__i386__`-only, as `unregister_game` already was.
14. **Desktop gate.** `tests/host/test_desktop_gate.py` had not linked since the SMB client (nw1:
    `apps/files/vfs.c` calls `smb_*`); with `apps/files/smb_client.c` linked, five stale expectations
    appeared and were brought to the current contracts: the portrait size comes from
    `start-orb.json` (18 px since fx-t31, was 24), the first-frame portrait check uses the runner's
    evidence model (edge cells blend with the pill), the notification pause uses the notification
    centre (8 ms slide-in frame), the links worker has its desktop as `links_start` gives it, and the
    session services are the print spooler (with its fx-notify channel on fd 3) and peer sharing.
15. **Other harness defects.** `dosbox_properties_test.c` used a positional `struct dosbox_startup`
    initializer that fx-bc-dospipe's new `pipe` field broke (designated now);
    `test_control_jobs.py` ran its binary from the caller's directory although the harness browses
    `assets/cursors` relative to the checkout (`cwd=ROOT`).

16. **Frame limit (not changed here).** `test_dosbox_ui`, `test_fx_bc_w32b` and `test_pwst` (run with
    a worktree SDK from `scripts/build_sdk.sh`) stop at the 4 KiB production frame limit in desktop
    `main` (7612 bytes) and `desk_arrange_undo` (14160 bytes). Both frames are identical on this
    branch's base (a9ecc655b) and are fixed on the integration branch by fx-bc-w32q round 5
    (7b901c85d: the slot-sized tables static), which this branch does not carry; repeating the hunks
    here would only conflict with fx-bc-acc1's SerialKeys poll slot. With those hunks applied
    temporarily the three suites pass (3, 5 and 6 tests).

### Host evidence (round 2)

- `test_tasks.TasksTests.test_menu_clicks_follow_the_image_inventory`: every Start case of every suite
  is a regenerator target, lands on Programs and on its program's row, and is already what
  `--regenerate` writes. On the round-1 suites it fails for `usb-wheel-uhci` and
  `files-usb-transfer-qemu-t23`.
- `test_desktop.AppCaseReplayTests.test_usb_shell_case_replay` replays `usb-wheel-uhci` through the
  production desktop (USB models): demo launched, stage 6, keys 4. The round-1 path replayed the same
  way launches `update` and ends at stage 1 (`RESULT success=0`).
- `tests/host/netsurf/test_probe.py` `test_start_route_follows_the_shell_menu`: the probe route is
  Windows key, P, click, and the click lies in the NetSurf row of the model; the Display probe route
  uses only access keys.

## Amendment fx-noregister (2026-12-19): Register Now removed

Owner decision 2026-12-19: CiukiOS is free, registering a copy means nothing to its users and no server receives
anything, so Welcome to CiukiOS no longer offers "Register Now". Welcome has three items (Connect to the
Internet, Discover CiukiOS, Maintain Your Computer); the first, Connect to the Internet, is selected and its
description shown when the window opens, and the buttons start at the top of the list (y = 80, pitch 46).
Removed: the item and its page, the Name/Organization form, the Register button, the host's `save_registration`
callback and the `welcome_registration` record, `WELCOME_FIELD`, the registration reads in `welcome_main.c`, the
registration paragraph and keywords of the `welcome-screen` help topic, and the Italian catalog entries. Windows 98's
own Resource Kit (wrkc03_2.htm) lets a setup script disable the Register Now option ("Do not show the Windows
registration wizard") and takes the registered user and organization from Setup's `[NameAndOrg]` Name/Org, so the
Welcome item is optional there and the registered owner does not depend on it.

Kept: System Properties > General still reads `Desktop\Registration` (`Owner`, `Organization`) and shows
"Registered to:" when an owner is there (`apps/control/main.c`, `registration_load`). Setup does not write these
values (it asks for a user name only), and Welcome was their only writer, so the row stays hidden until something
writes them. Host evidence: `welcome_test.c` (three items, first selected with its description, layout without a gap,
unique mnemonics, no "register" text) and re-pinned `welcome-setupui-goldens.json`.
