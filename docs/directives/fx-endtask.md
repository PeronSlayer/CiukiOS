# fx-endtask — program end, End Task and the "not responding" dialog like Windows 98; honest game-check figures (2026-11-21)

Trial machine, image d44cde08 (upd12l), self-test `games.worms` at 10:01: Worms Armageddon ran (1169 presents, intro
captured, frontend reached, "(1) QUIT" pressed) and exited normally (`[win32] exit pid=27 code=00000000
reason=normal`, netlog legacy/local/physical/unknown/net/boot-000047-d44cde08-*.log lines ~2600-2740). During its
3.5 s shutdown the desktop logged `[desktop] end task timeout pid=27 window=4` and `end task dialog
kind=not-responding pid=27`, and the dialog "Program — This program is not responding ... End Task / Cancel" is still
on screen after the process has gone (screenshot legacy/local/physical/upd12k/desktop-after-worms-1003.png, read in
place, private). An AutoPlay dialog (OK/Cancel) for the Worms CD in the drive is also open behind it. The check
reported `reason=desktop_not_restored desk_frames=18446744073709551598`: the desktop did compose afterwards (`animate
kind=open frames=18 fps=53`), so the figure is an unsigned underflow (games.inc game_desktop_back:
after.frames - before.frames) and the verdict is false. Area method (docs/directives/fx-areas.md): fix the classes,
not the instance. Model claude-opus-5-5, effort high. Base wt/beta-img53L (14e547fde). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-endtask. No commits, no QEMU, no image builds.

1. Research Windows 98 behaviour first and record the links (Resource Kit in build/rskt, Microsoft KB on
   HungAppTimeout/WaitToKillAppTimeout, Close Program dialog, Wine's user32/win32u hung-window logic): when the
   "not responding" dialog appears, that it is bound to the target process and closes by itself when the process
   ends or answers, and that a process already in ExitProcess (threads terminating, windows being destroyed) is not
   "hung". Then audit apps/desktop/client.c (close/End Task/hang paths, DESK_HUNG_NS, end_task_ns,
   desk_end_task_open) and every other dialog opened on behalf of a process (crash dialog, end task, AutoPlay
   prompts, CD prompts) for the same lifetime defect: none may outlive its process or open after the process exit
   was reported. Who asked End Task here (the self-test's quit path in apps/areatest/games.inc, a close request)?
   Make the self-test quit the way a user does and record which path it took.
2. AutoPlay at start with a CD already in the drive: compare with Windows 98 (AutoPlay on insertion and at shell
   start, autorun.inf open=, the "AutoPlay" prompt only where Windows shows one) and align; the dialog must not sit
   behind other windows forgotten.
3. Self-test honesty: game_desktop_back and every other figure computed as a difference of counters must not
   underflow (signed delta, or the counter's real semantics: find why `frames` went backwards — a reset on lease
   end, another window's counter, a wrap) and the verdict must follow the real desktop state. Game checks find the
   installed executable from the Start menu shortcut / App Paths when the configured path is absent (Worms was in
   "C:\Team17\Worms Armageddon", the list said Worms_Armageddon; fixed in 14e547fde with a quoted path).
4. Host tests for each case (dialog closed by process exit, no dialog for an exiting process, no underflow), suites
   green (tests/host/desktop/test_desktop, test_v3, test_area_selftest). docs/validation/fx-endtask.md and report
   build/codex/fx-endtask-report.md with what the lead must check on the trial machine.
