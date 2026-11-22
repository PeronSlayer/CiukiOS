# fx-w32fix — the first Win32 launch never shows its window on the integrated image (acc-desktop-cd FAIL) (2026-11-22 12:05)

QEMU acceptance on the integration image of c159308e5 (image a7530f8447db02dc, built 11:16, smoke 4/4 PASS):
`acc-desktop-cd` FAILS at step b1-win32-window — "timeout after 60 s waiting for [desktop] focus pid=<boot_win32>
window=... titled=1" — the boot Win32 program (CDPLAYER.EXE) reaches `stage=ready` but its window never appears.
Serial log (copied, local): /home/peronslayer/Desktop/CiukiOS/legacy/local/qemu-evidence/acc-desktop-cd-c159308e5-serial.log
What it shows: `[console] [registry] lease refused check=query_peer fd=6 endpoint=26 error=-3` followed by
`[registry] link retired check=lease endpoint=26 error=-3`; `[user 39] [w32srv] slow-rpc op=atom_add ms=559..3048 pid=12`
repeatedly; `[win32] activity pid=12 ... blocked_ms=27251 longest=IPCReceive ... peer=6:w32srv`; w32srv storage barriers
of 0.25-1.8 s and `publication_retry task=w32srv op=truncate`. The program spends its time blocked on w32srv RPCs.
Suspects (merged on the integration line since the last green acc-desktop-cd): fx-gamesquit round 2-3 (registry account
check once per link, then only a kernel peer check per request — `query_peer` — and the "client dying mid-request"
change), fx-sshchk rounds 2-4 (user hives kept/unloaded per request, commit after each request), fx-redswin32/
fx-winerecord (H1 relay, upper DLLs), fx-xprocwin is NOT merged. Find the cause on the host (reproduce the w32srv/registry
sequence of a first Win32 launch: atom_add, registry opens, the peer check of the w32srv connection — the endpoint
the kernel answers ESRCH for), fix it at the cause, and add the regression test. Also explain why each atom_add costs
a storage barrier (atoms are not supposed to be durable) and fix it if it is a defect.
Model claude-opus-5-5, effort xhigh. Base wt/beta-img53L (bf1afc778). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-w32fix. No
commits, no QEMU, no image builds (the lead re-runs acc-desktop-cd). Suites green (win32_broker, registry core,
w32srv, runtime protocol, user32, desktop, installers touched). Report build/codex/fx-w32fix-report.md.

## More evidence (2026-11-22 12:10)

The same image also FAILS acc-hl: the Half-Life installer's copy dialog ("Sto copiando...") never appears within 600 s
(acc-hl-install, acc-hl-gl), so the installed hl.exe never exists (acc-hl-play). Serial (local, private):
/home/peronslayer/Desktop/CiukiOS/legacy/local/qemu-evidence/acc-hl-install-c159308e5-serial.log — check it shows the
same registry/w32srv pattern, and make sure your fix covers installers too.

## Lead decisions on round 1 (2026-11-22 13:04) — round 2

Round 1 committed (9043a77f8) and merged; the lead rebuilds and re-runs acc-desktop-cd / acc-hl now.
1. Defer w32srv's checkpoint while requests are flowing (cap ~10 s), so a burst never pays two fsyncs every 2 s.
2. The registry service's hive commit (wr_commit) truncating its slot files: fix it the same way (overwrite in place,
   readers accept a longer file than the checksummed length), relaxing the CRG format checks in every reader
   consistently, with tests. Also measure how often hives are committed since fx-sshchk round 4 unloads (and commits)
   an unused hive after each request: if the console user's or a running program's hive is committed and unloaded per
   request, that is wrong (Windows keeps a logged-on user's hive loaded for the session) — fix it so loaded hives are
   committed by the lazy flusher, not per request.
3. Reword the registry service's disconnect log: an ordinary client close is not a refused lease.
4. The desktop's daily registry backup must not run into libreg's 5 s RPC deadline: chunk it or give its worker the
   appropriate deadline, as a background job.
5. Suites green (w32srv, registry core/checker, win32_broker, user32, desktop, installers host services, fs group
   w32srv-atoms), report.

## Lead decisions on round 2 (2026-11-22 13:57) — round 3

Round 2 committed. QEMU on the round-1 image: acc-desktop-cd PASS, acc-indexed-ddraw-640 PASS (acc-hl running).
1. Hives: the same wait-while-busy rule as w32srv (flush 2 s after the last request, cap 10 s).
2. The daily backup must not hold the registry service for 5-7 s: take a consistent snapshot of the hives cheaply (the
   in-memory images under the service's lock, as Windows' Registry Checker copies the hives) and write the backup from
   the snapshot on a worker, so clients never wait for the disk.
3. HKU hive unloaded after the lazy commit: accepted.
4. Audit the ~32 app files that rewrite non-empty files with O_TRUNC: for every file rewritten often (settings saves,
   journals, caches, the desktop's state files), overwrite in place or write-new-then-rename as the file's crash rule
   requires; list the rest with the reason they can stay.
5. Suites green, report.

## Lead decisions on round 3 (2026-11-22 15:22) — round 4, last

Round 3 committed (2f6f9254b) and merged into the integration line (d4b3f7aa6). QEMU on image 4172060c (with round 2):
acc-desktop-cd and acc-indexed-ddraw-640 PASS.
1. Icon cache: overwrite in place (it is checksummed and can be regenerated; a bad checksum means rebuild). Control
   Panel window geometry, Task Scheduler state and the mail caches keep the temporary file + rename (user state, crash
   rule). Record the reason per file in section 8.4.
2. System Backup's export and System Recovery's capture: take the same in-memory hive snapshot as the Registry
   Checker backup (service thread copies, worker writes), so neither commits hives nor blocks other clients during
   the write. Host tests for both, with the old code failing them.
3. Use the integration SDK for the i686 compile checks: CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk
   (built today from the integration head); rerun test_recovery_set and test_account_recovery with it.
4. Rerun the affected suites (registry, win32_broker, registry checker, sysrecovery/backup, desktop keymap, recovery,
   whole host_fs_tests.sh) and report.
