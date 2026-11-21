# fx-q3stab — kernel panic in identity_change, Quake III that never ends, process exhaustion that silences SSH (2026-11-21)

Trial machine, image d44cde08 (upd12l), automatic Quake III self-test while the owner is away (netlog
legacy/local/physical/unknown/net/boot-000048-d44cde08-d847e17751717fa5.log, read in place, private; game reports
legacy/local/physical/upd12k/games-q3-agp0*, games-q3-agp1*). Area method (docs/directives/fx-areas.md): fix each
class completely. Model claude-opus-5-5, effort xhigh (kernel). Base wt/beta-img53L (9b2bf3906). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-q3stab. No commits, no QEMU, no image builds (lead only).

## What happened (in order)

1. `games.q3.menu` (pid 17) reached the menu (24 fps) and at the quit phase the self-test's old End Task path
   (`[desktop] end task timeout pid=17 window=5`, `end task dialog kind=not-responding pid=17`) did not end it:
   `present_lease=revoke token=5508 result=-16` three times, then 0; Quake III kept rendering; `quit_timeout` after
   30 s. Same for `games.q3.timedemo` (pid 19, timedemo completed: 1346 frames, 20 fps). Both processes stayed
   alive. Quake III's window procedure turns WM_CLOSE into `quit` (ioq3 win_wndproc.c), so a close that reaches it
   should end it; End Task after its dialog must TerminateProcess like Windows 98.
2. Two more Quake III instances started later (pids 40, 42); pid 42 held the lease, 19 and 40 looped
   `display request=refused ... error=-16 ... holder=42`.
3. `ciuki-areatest: capture: No more processes`; two SSH sessions authenticated and `Exited normally` without
   executing their command (`ciuki-update display3d agp=1`, `ciuki-reboot`): the session could not spawn its
   shell, silently. The machine never rebooted between rounds.
4. 11:23:40 kernel panic: `probe=panic event=PANIC vector=14 error=00000000 eip=c050bfb2 cr2=00000000
   task=storage-writer why=kernel_exception`, registers `eax=00000000 ebx=c0b6af54 ecx=0000618d edx=cbb72660
   esi=0000007e edi=c0b7f9f8`. eip = `identity_change` (src/kernel/fs/vfs.c ~1404, build 14e547fde, kernel sha
   0529fd62…): the loop over `v->descriptions[]` read `d->node->volume` for a slot with `d->refs != 0` and
   `d->node == NULL` (instruction `cmp %edi,(%eax)` with eax = d->node = 0). The comment there claims description
   slots cannot close/reopen during the callback; that invariant is false somewhere (open/close/dup, error paths
   under exhaustion, process teardown of the leaked games).

## Work

1. Panic: find every path where a description slot is visible with refs > 0 and no node (or a node being torn
   down) to another task — open/dup/inherit/close, failure paths when node or handle tables are full, process exit
   — and make publication atomic under the lock identity_change relies on (or make every reader safe by the same
   rule). Audit the other walkers of `descriptions[]`/`nodes[]` for the same assumption. Host test that reproduces
   the interleaving (storage-writer identity callback vs. open/close under exhaustion).
2. Program end: WM_CLOSE / SC_CLOSE delivery to a full-screen lease window (does it reach Quake III's window
   procedure while it holds the lease?), End Task's TerminateProcess after the dialog (Windows 98), lease revoke
   returning -16 while the holder is being closed, and termination of a lease holder that is rendering (DRM job in
   flight, fences, display revoke) — a terminated game must always end within a bounded time and release the
   lease. Coordinate with fx-endtask (merged bf5440595: the self-test now quits with Alt+F4 and End Task after 15 s;
   the dialog closes with its process).
3. Exhaustion: what filled the process table (four Quake III with their threads, or leaked tasks/zombies)? Make the
   limit Windows-class for this hardware or reclaim properly, and make every spawn failure loud: the SSH session
   must report the error to the client (exit status and message) instead of exiting normally; the self-test must
   refuse to start a game while an instance of it is still running.
4. Host tests for each class; suites green (kernel host suites, tests/host/fs, tests/host/test_sshd,
   tests/host/desktop/test_desktop, win32 user32/ddraw/opengl tests). docs/validation/fx-q3stab.md and report
   build/codex/fx-q3stab-report.md with what the lead must check on the trial machine.

## Lead decisions on round 1 (2026-11-21 17:29) — round 2

Round 1 is committed (403891cca) and merged in wt/beta-img53L (90d7838ff; the Dropbear patch's two spawn-failure paths
were unified by the lead as `ciuki_command_failed(channel, chansess, error, pty)` with ciuki_ssh_refusal_text).
Trial machine after fx-endtask (upd12m, 2026-11-21): Quake III quits through Alt+F4 in 3-6 s, no instance left.
1. The self-test presses End Task in the "not responding" dialog as a Windows 98 user would (new desktop protocol query;
   fx-endtask is merged, the area is yours now), so a game the self-test started always ends; record it in the
   game's figures (`quit_via=...,dialog_end_task`).
2. 64-process limit kept: accepted.
3. The lead runs the full host suites on the integrated tree now and will hand the remaining reds (GPU replay glwindow
   helpers, s3virge_ddx, kernel_latency, schedtask, user32 fixtures) to a dedicated lane; do not fix them here.
4. Suites green for what you touch; report build/codex/fx-q3stab-report.md.
