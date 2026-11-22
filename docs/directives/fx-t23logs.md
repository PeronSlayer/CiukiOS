# fx-t23logs — everything the owner met on the trial machine away from the lab (upd12n, 2026-11-21/22)

The owner took the trial machine (upd12n, identity 70a5bc3c, agp=1, C: 59 GB) away and "tried a few things"; then
asked the lead to read all the logs and work through the night. Logs copied at 00:44 on 2026-11-22 (private, read
in place, never commit or quote personal content):
- /home/peronslayer/Desktop/CiukiOS/legacy/local/physical/t23-20261122/BOOT2.LOG = boot 57 (lab: self-test games run at
  20:40-20:47, then the machine was taken away still running or shut down), BOOT1.LOG = boot 58 (away, no network:
  DHCP off; Files launched, then Half-Life pid 31 ran for minutes at its in-game menu — "Load or Save Game",
  "Order Half-Life" buttons — with [3d] calls windows of 4-6 s and one wall_ms=50479, [mem] reclaim stalls=127-132,
  until "end task dialog kind=not-responding pid=31" and End Task killed it), BOOT.LOG = boot 59 (back in the lab,
  now; also streamed: legacy/local/physical/unknown/net/boot-000059-70a5bc3c-*.log), SSH.LOG, SSH1.LOG, SCANDISK.LOG
  (several "not shut down properly" runs, one with lost fragments), ciuki-logs-blackbox.txt (previous boot's black box).
- The owner reports: "quando ho inserito una chiavetta da 64gb non me l'ha letta" (handled by the sibling lane
  fx-usbstick — leave USB to it) and that a USB mouse "didn't work" because it was switched off (not a defect).

Work (area method, docs/directives/fx-areas.md; Windows 98 behaviour; model claude-opus-5-5, effort xhigh; base
wt/beta-img53L dc66d4e46; worktree ~/Desktop/CiukiDEV/CiukiOS-wt-t23logs; no commits, no QEMU, no image builds):
1. Read the three boot logs completely (they are large: work through them by subsystem with grep/awk, not by reading
   everything into context) and list every user-visible failure or anomaly: hangs, "not responding", End Task, crashes,
   slow phases (frame/present times, [desktop] stall, [mem] reclaim stalls, swap/paging, audio underruns), failed
   launches, refused operations, error records, unclean shutdowns (SCANDISK.LOG: why was C: "not shut down properly"
   — power button, battery, a shutdown that never completed?), anything after the owner's actions. Reconstruct what
   the owner did, step by step, from the records.
2. Half-Life in boot 58: find why it stopped responding at its menu (the not-responding detector's evidence: which
   thread, which wait — the [win32] activity lines show waits on 257 and WaitOnAddress — message-queue starvation,
   a deadlock between its threads, the display lease, memory pressure: what filled 512 MB?), and fix the cause. The
   same Half-Life passed the self-test in boot 57: say what differed (no network, longer session, agp=1, the menu
   actions he took).
3. Fix every other class found in item 1 completely, with host tests that reproduce the records. For anything that
   needs the trial machine to prove, write the exact check.
4. Report build/codex/fx-t23logs-report.md: the reconstructed session, every finding with its evidence (file:line in
   the logs), cause, fix, tests, and what remains for the trial machine. Coordinate through the report with the
   running lanes (fx-gamesquit: Half-Life/Worms/registry RPC; fx-q3cpu: render3d/DRM; fx-animfluid: desktop; fx-sshchk;
   fx-suitereds; fx-hangdiag2; fx-usbstick).

## Lead decisions on round 1 (2026-11-22 01:47) — round 2

1. D1: follow Windows. A program that keeps answering (pumps its messages) is never declared "not responding",
   however many times Alt+F4 is pressed; Alt+F4 sends the close again. "Not responding" (the End Task dialog and the
   ghost window) only for a window that has not processed messages for 5 s (Windows' IsHungAppWindow rule), and
   Ctrl+Alt+Del → Close Program stays the way to end any program. Update the earlier rule and its host test, and the
   self-test's quit logic if it relied on it.
2. D2: the boot log must cover the whole boot. Rotate within a boot instead of cutting back to the prefix (segments
   kept up to a bounded total — size it for a 512 MB machine and a full evening; old segments dropped first, the boot
   prefix always kept), and stop periodic DOS performance records from crowding everything else (rate or aggregate
   them; protected only while a DOS session's evidence is being collected). ciuki-logs must be able to read every
   segment. Host tests.
3. D3: follow Windows 98 — no ScanDisk at start after a clean shutdown; trust the FSInfo free count written at the clean
   shutdown (fx-sshdisk made it exact), check only after an unclean one or when the dirty flag is set. C: must not stay
   read-only for 7.6 s on a clean boot.
4. Half-Life's launcher recreating its hidden Configure page 14 times in 20 s: look for the CiukiOS message that makes it
   do so (WM_SHOWWINDOW/activation/focus storms around a pending dialog) with the user32 trace on a host replay.
5. Suites green, report with T1-T3 and the new trial checks.

## Lead decisions on round 2 (2026-11-22 09:01) — round 3 (last)

Round 2 committed (e9f55b81a) and merged (fad941490).
1. X1: yes — accessibility events reach the desktop only when some program has subscribed (Windows delivers WinEvents
   only to installed SetWinEventHook hooks); the protocol change in apps/desktop/protocol.h with its ABI/abi_layout rows
   if public, host tests (no events without a subscriber, events with one, subscribe/unsubscribe races).
2. X2 (12 segments, at most 1/8 of free space) and X3 (no FAT-copy comparison on a clean start, as Windows 98):
   accepted.
3. Suites green, report.
