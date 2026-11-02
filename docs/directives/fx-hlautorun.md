# fx-hlautorun: the Half-Life CD AUTORUN.EXE runs but never shows a window; shutdown then fails with error 16

- **Written:** 2026-11-02 17:55 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-hlautorun`, branch `wt/fx-hlautorun` from `wt/beta-img13` (`a33d8d030`).

## Evidence

**Trial.** The trial ran on real hardware with beta-img13: hardware image `e53ffd38`, build `a33d8d030`. The private log is read in place: `legacy/local/physical/e53ffd38/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`.

**The owner reports** two things:
- they started the Half-Life installer from the CD and nothing happened;
- after log-off, shutting down from the logon screen showed error 16.

**Part A: AUTORUN.EXE (about lines 13495–14046).**
- **pid 21** is `D:\AUTORUN.EXE` (PE `361d8f6c:0003b000`).
  - It starts and calls the stubbed `kernel32.dll!CreateActCtxW`.
  - It reads 680,448 bytes in one `ReadFile` (532 ms).
  - It then waits in `IPCReceive:2147483648:64:~510` slices for about 2 minutes.
  - It never creates a window: there is no `[user32] create` or `[desktop] window` record for pid 21.
- **pids 23 and 25** (second and third launches) exit with code 0 at once. That is the usual single-instance check, because pid 21 still runs.
- **At 3,373,950 ms** pid 21 does a `ReadFile` of 441,856 bytes. It fails after 2 s with error 1117 (`ERROR_IO_DEVICE`), and pid 21 is then killed.
- **The desktop** logs `autoplay launch action=3 pid=0` around the first launch.

Find what the autorun waits for before creating its window, and what it read. Possibilities:
- a bitmap or resource file;
- a palette or display-mode query;
- a DDE or shell call;
- `CreateActCtxW` failing in a way the program treats as fatal;
- a message or timer that never arrives (compare with fx-q3ping, worktree `../CiukiOS-wt-fx-q3ping`, the message-wait wake defect).

Fix the cause so the autorun shows its menu and its "Install" starts the installer. The CD is the owner's Half-Life media, so it is not available here. Work from:
- the PE import table and resources, if a copy is under `third_party/` or `build/downloads/`;
- the documented behaviour of the Win32 APIs it imports;
- otherwise a synthetic fixture with the same API sequence.

Never copy commercial bytes into tracked files.

**Part B: error 1117 on the CD read.**
- At line 81, the optical unit reports `stage=tur result=-5 … key=02 asc=3a` at boot (medium not present), which is expected before the disc is inserted.
- Find out why a later 441,856-byte read of the disc fails with `ERROR_IO_DEVICE` after 2 s. Possible causes are the ATAPI read size or timeout, a read crossing a file extent, or spin-down.

**Part C: shutdown error 16 (EBUSY).**
- The log ends at `[power] power off requested by pid 5 attempt=1 progress=0 storage=pending` (line 14109) and a few storage barriers. The EBUSY happens after that and never reaches the disk log.
- Find every `-EBUSY` on the orderly power-off path that is reachable from the logon screen after a log-off: `src/kernel/core/power_source.c`, `power_quiesce.c`, the storage shutdown namespace (f2-11, f2-38) and optical/CD volume detach.
- Check the case of a mounted CD whose last read failed, and whose reading process was killed.
- Fix the cause.
- Make any shutdown failure log the refusing component and errno to the serial and to `BOOT.LOG` before the message appears, and show the component in the logon UI message.

## Tests (`nice -n 19`)

- the win32 host suites with a fixture reproducing A;
- the ATAPI/optical and storage shutdown host tests with B and C cases;
- `scripts/test/host_kernel_tests.sh`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-hlautorun-report.md`.
