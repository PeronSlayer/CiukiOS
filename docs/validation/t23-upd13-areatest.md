# Trial machine: full area self-test on upd13 (2026-12-01)

Owner request, 2026-12-01 14:25: after installing the package, run a complete self-test of every function and record
every irregularity or bug, graphical ones included.

## Run

| Item | Value |
| --- | --- |
| Package | upd13 (target identity ad159f19), build db61cc279, boot 101 |
| Self-test | `ciuki-areatest start` (all areas), run 64319f93 / b9182be2, 18:04-18:35, 31 min |
| Evidence | `legacy/local/physical/upd13/` (AREAREPORT.TXT, AREATEST.LOG, 137 screenshots, contact sheets; private) and the boot 101 network log |
| Checks | 78 PASS, 109 FAIL, 16 skipped, 14 unchecked, 38 kernel-only |

**Environment that affected the run:**
- The Half-Life CD was in the drive. Its AutoPlay prompt ("What do you want CiukiOS to do?") stayed open behind the self-test from 18:11 to 18:27; it is visible in every desktop screenshot.
- The Worms Armageddon CD was not in the drive.

## Failures by kind

| Kind | Checks | Notes |
| --- | --- | --- |
| Open animation below 50 fps (`anim_fps_low`) | 67 | See "Animations" |
| Animation frame over budget or too few frames | 15 | `anim_frame_slow` 8, `anim_frames_low` 7 |
| Functional and log checks | 27 | Table below |

## Functional failures

| Check | Reason | Cause found | Class | Action |
| --- | --- | --- | --- | --- |
| cx3.folder_lifecycle | step 9 adopt | The self-test's Files window opened a folder; the desktop routed it to the resident Files process (fx-filesresident), which the self-test does not observe | upd13 regression | Fixed in upd13b: folder windows requested from a window in the self-test scope get their own process (`launch_files_private`) |
| input.backspace | log reject | Win32 EDIT fixture got "abc123" instead of "abcabc123": the Ctrl+C / Ctrl+V paste inserted nothing | regression after upd12t (passed on upd12q-upd12t; skipped on upd12z) | Open. The EDIT control gives up silently when OpenClipboard fails (copy and paste); candidates: the clipboard left open or promised by the resident Files (upd13), the upd12z render waits. upd13b records every refused OpenClipboard and failed Set/GetClipboardData (`[user32] clipboard ... failed`) for the next run |
| xf.bitmaps | log expect missing | `[rtfm] FAIL bitmaps.0-3` (GDI bitmap fixture steps 5-6) | open | To investigate |
| shell.menu | entry without icon | 160 entries: 1 without icon, 1 with a generic icon (third-party submenus: WinRAR, Starcraft help) | open | To identify the entry and give it its file's icon |
| fm.rename_undo | step 7 dialog | Expected dialog not seen | open (may be the AutoPlay prompt holding the focus) | Rerun with an empty drive |
| fm.copy_to | step 14 exists | Copied item not found at the destination | open | Rerun with an empty drive |
| cx2.tray_fixture, cx3.track_limits | step 1 open (5.5 s, 10.8 s) | The fixture window did not open in time | open (focus or load) | Rerun with an empty drive |
| cx2.rightdrag_move/copy/link/cancel, cx3.drag_feedback | step 8 observe | Right-drag menu or drag feedback not observed | open (the AutoPlay prompt overlapped the drop area) | Rerun with an empty drive |
| cx2.network_tray | step 5 observe | Tray network state not observed | open | Rerun |
| cx2.mdi | log expect missing | The device log says PASS; a host-side expected line is missing | log predicate | To check the predicate |
| cx3.print_wordpad, cx3.print_browser, cx2.pif | step open errno 3 (ESRCH) | The program started by the step was gone within 0.7 s | open | To investigate |
| cx5.dos_idle | observer cleanup errno 2 | Observer file missing at cleanup | self-test harness | To investigate |
| acc.cdplayer | not settled | The CD Player was playing the Half-Life CD's audio track; its time counter repaints continuously | environment | None (expected while playing) |
| games.worms.match | error dialog | "Please insert the Worms Armageddon CD" | environment | Rerun with the Worms CD |
| games.hl, games.hl.newgame | quit fallback | The menu quit did not end the game; Alt+F4 did (menu reached after 84.7 s) | open | To investigate |
| browser.netsurf, browser.local_page | animation ring without image | The open animation drew the outline only | open | To investigate |
| core.logon_motion | logon frame slow | Longest frame exactly 20.0 ms at the 20 ms limit | known (logon motion item) | Open item |
| shell.session_fluid | Start menu slow | First Start menu 2.9 s after logon; 14 stalls of other tasks, the longest 1.05 s; wallpaper decode 586 ms | open | To investigate |

## Animations

- Boot 101 (self-test): 172 opens, mean 47.4 fps, 101 below 50 fps, longest frame 91 ms.
- Boot 99 (the owner's use of upd12z, same morning): 10 opens, mean 52.6 fps, 3 below 50 fps, longest frame 47 ms.
- The self-test opens a window every few seconds while its own observers and logging run, so the two boots are not
  the same load. upd13's only animation change is the boost from the motion's start (fx-animprep).
- An A/B run on the same image, with and without the boost, decides it. Until then the cause is open.

## Resident Files on the trial machine

`shell.files` started Files in 274 ms (pid 32). `shell.files_documents` then opened its window in the same process in
42 ms. The resident path works on the hardware.

## Graphical and wording findings (screenshot review)

| Where | Finding |
| --- | --- |
| CD Player | "Repeat: Off" and "Random: Off" are push buttons that carry a state (design language principle 4) |
| Sound Recorder | "Source: Microphone" push button carries a state |
| Character Map | Font and Unicode subset lists show a clipped second column ("Libe", "IPA Ex", "Greek") without an ellipsis |
| Phone Dialer | The speed-dial column is clipped at the bottom (button 8) |
| Disk Management | The graphical view is a thin bar above a large empty area; the legend sits far below |
| System Information | 20 resource conflicts reported for 49 devices; "Some entries are not shown (list is full)" |
| CiukiOS Update | A full striped progress bar while idle with no update in progress |
| Page Setup | Letter is the default paper with the Italian region |
| Accessibility Wizard | Wizard buttons (Next, Cancel) and the Control Panel command row (OK, Cancel, Apply) on one page |
| Internet Options | Sections as a row of push buttons instead of a tab strip |
| Game controllers | "Change refused. Check connection and calibration points." shown on opening |
| Install New Modem | "Windows will now try to detect your modem" (should name CiukiOS); bold body text unlike other wizards |
| Passwords | "Windows password", "Change Windows Password..." (should name CiukiOS) |
| Performance, About CiukiOS | Decimal point in "510.9 MB" and "56.2 GB free of 59.5 GB" while the region's separator is the comma (Files shows "59,5 GB") |
| Taskbar & Start Menu | Breadcrumb "Taskbar _Start Menu": the "&" is drawn as a mnemonic |
| User Accounts | The password explanation is clipped at the right edge ("not over the netw") |
| Help | Topic text hard-wrapped mid-sentence ("Files may be up to" / "60 KB.") |
| Drive Properties > Tools | Buttons not aligned with their sections; Backup has no description |
| Task Manager | "Mem Usage: 133M / 510M" (units as Windows: KB/MB); the AutoPlay prompt is listed as an application |
| Starting program (CiukiDOS) | The DOS checks' screenshots show "Loading CiukiDOS... Preparing" rather than the program |

## Fixes in upd13b (2026-12-01)

| Finding | Fix |
| --- | --- |
| Passwords, Install New Modem name Windows | "CiukiOS" in the strings; the TAPI dialogs use DS_SETFONT 8 pt "MS Sans Serif" (the bold System font was used for the whole dialog); Cancel, Finish, Close, Add translated |
| Decimal point in Performance and About | the Regional Settings decimal separator (`CIUKI_SIZEFMT_DECIMAL`) |
| Task Manager "133M / 510M" | "133 MB / 510 MB" |
| "&" drawn as a mnemonic in the breadcrumb | the footer doubles a literal "&" |
| Letter default with the Italian region | A4 when the measurement system is metric (`CIUKI_USER_METRIC`, libciuki `__ciuki_user_metric`): libprint, Paint, WordPad |
| CD Player state buttons | Continuous play and Random order check boxes; the program is translated (W32_TEXT) |
| Sound Recorder "Source: Microphone" button | a Source drop-down list of the device's inputs |
| Character Map clipped list columns | Font and Unicode subset drop-down lists |
| Phone Dialer clipped speed dial | window 360 px high |
| User Accounts clipped explanation | the password state on two lines (the account list one row shorter) |
| Help hard wrap ("60 KB.") | a continuation line that starts with a number is joined unless it is a numbered step |
| CiukiOS Update full bar while idle | the bar moves only while a package is verified, copied or finalized |
| Game controllers "Change refused" on opening | a discovery without a controller reports "No matching controller" |
| Internet Options push-button row | the seven pages on the sheet's tab strip |
| Accessibility Wizard with the Control Panel command row | Back, Next and Cancel only |
| Drive Properties > Tools | the buttons at the right of their sections; Backup described |
| Disk Management graphical view | one row per disk with partition blocks (name, size, file system); the legend under the last disk |

Still open: input.backspace (records added), cx3.print_wordpad / cx3.print_browser / cx2.pif (the program left
without a window, or the self-test did not see it), System Information conflicts (needs the machine's device list),
the Start menu entry without an icon, games.hl quit, NetSurf animation ring, shell.session_fluid, xf.bitmaps,
cx5.dos_idle, cx2.mdi, the animation frame rate.
