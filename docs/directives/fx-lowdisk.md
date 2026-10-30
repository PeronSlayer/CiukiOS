# fx-lowdisk: the low disk space notice never steals the foreground

- **Written:** 2026-10-30 13:49 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **Blocks the DOS acceptance cases that install large games (acc-dos-quake and others).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-lowdisk`, branch `wt/fx-lowdisk` from `wt/integ-beta` (`a8afb0bbd`). The low-resource notices come from integration 12.

## Evidence

The DOS calibration of Quake ran on the Beta image `3a7c03d8…`, run `b3f0fb2d`; `build/codex/evidence/quake-b3f0fb2d-serial-2700-2760.log` holds the serial lines.
- **The notice takes focus.** Mid-install, while the DOS Box showed "Prepare to enter Quake! Press any key", the desktop opened `[desktop] message icon=warning title="Low disk space" …` and gave it the focus: `[desktop] focus pid=0 window=3 … app=Low_disk_space`.
- **What the stolen keys did.** The user's next Enter pressed "Disk Cleanup". Later keys went to Files ("Please insert a disk into drive D:"). The DOS program never got its input.
- **Why it fired.** The C: free space crossed `lr_disk_threshold()`: 10 % on volumes up to 512 MiB, so about 51 MiB of a 509.9 MiB C: with 128.2 MiB free at boot.
- **Why it can return.** `lr_next()` defers only for fullscreen and busy states, not for a foreground windowed DOS Box or any other foreground application.

**Windows 98.**
- **Foreground lock.** Since Windows 98, a process that is not the foreground process cannot take the foreground (`SetForegroundWindow` rules, `SPI_GETFOREGROUNDLOCKTIMEOUT`, 200,000 ms by default). Its window comes up without activation and the taskbar button flashes.
- **The notice itself.** Windows 98's low disk space warning comes from the system (Disk Cleanup's low-disk notification). It does not take keyboard input from the application the user is typing into.

Research both the exact Windows 98 notice (who shows it, when, which thresholds) and the foreground-lock rules, and record the sources.

## Scope

1. **No focus theft by system notices.** Every desktop-originated notice must follow the Windows 98 foreground lock whenever another application window or a DOS Box has the foreground: the low disk and out-of-disk notices, low memory, the AutoPlay prompt, the error and information messages raised by the desktop's own services.
   - Such a notice is created shown but not active, below the foreground window, and flashes its taskbar button.
   - It takes focus only when the user clicks it, or when no application is in the foreground (the desktop itself has focus).
   - A modal notice raised in response to the user's own action, such as a dialog from a menu the user opened, keeps its current behaviour.
2. **Thresholds.** Align `lr_disk_threshold()` with what Windows 98 does on small volumes, and document it.
3. **Audit the class.** List every path that gives focus to a desktop-created window (`desk_focus` callers, notice/message creation, AutoPlay, balloons) and state for each why it may or may not take the foreground.
4. **Tests.**
   - A DOS Box (and a Win32 app) in the foreground while a low disk notice fires: focus stays, keys reach the program, the notice is visible and flashing, and a click on it activates it.
   - The same for the out-of-disk notice and AutoPlay.
   - The existing low-resource tests stay green.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19` and leak detection: the desktop host tests (`discover -s tests/host/desktop`), the taskbar and window model tests, user32 and the acceptance tests.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-lowdisk-report.md`.
