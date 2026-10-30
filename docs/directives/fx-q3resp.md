# fx-q3resp: the Quake III installer and the game answer the desktop within 5 s

- **Written:** 2026-10-30 00:34 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3resp`, branch `wt/fx-q3resp` from `wt/integ11b` (`53b62f28e`).

## Evidence

acc-t23 case `acc-quake3` on integration 11b, image `4b48ebd6…`, run `fe0671c0`. The serial log is `/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/test-runs/acc-t23/fe0671c0/serial.log`; read it, never modify it.

This image already contains the rounds 3 and 4 fixes:
- the scheduler relink fix;
- the delayed window-list and registry saves (fx-acc-round4 and its amendment);
- the event-driven Win32 audio worker at time-critical priority (fx-w32audio and its amendment).

The game now starts, presents its first frame and exits normally. The case still fails:
- `installer-never-not-responding`: 87, unchanged since round 2;
- `game-never-not-responding`: 5, down from 11.

**The installer** (`Q3ADemo.exe`, pid 10, VISE).
- Started at t≈180 s; it exited normally with code 0.
- From t=800 s to t=1069 s its windows miss the desktop's ping again and again:
  - windows: `Quake_3_Arena_Demo_Setup`, then the `Setup`, `Extras`, `Help` and `Quake_3_Arena_Demo` windows;
  - episodes of 11–25 s each.
- In the same phase:
  - `[cpu] top=` gives the installer thread (`Q3ADemo.#56`) 50–70 % of the CPU;
  - `[storage] vfs_hold drive=C … task=Q3ADemo.exe#56 op=read site=native waiters=1` appears 303 times, averaging 293 ms each;
  - `[sched] inherit from=Q3ADemo.exe#56 to=w32srv#37 level=9 reason=drive` and `inherit … to=storage-io#13 reason=io count=97`.
- The setup reads its own archive from the protected installer store `C:\Programs\Installers\Quake_III_Arena_Demo\`.

**The game** (pid 15). The `Quake_3_Console` and `Quake_3__Arena` windows miss pings for 5–8 s, three or four times during start-up and level load. The top line then shows `quake3.e#67` at 65 %.

Windows 98 considers a window hung when its thread has not retrieved messages for 5 s (the `HungAppTimeout` default, 5000 ms). The same installer and game do not hang on Windows 98 on a Pentium III. Research VISE's message pumping during file extraction, and Windows 98 read-ahead and VCACHE behaviour for sequential reads of a large file; record the sources.

## Scope

1. **Explain each class of episode with figures from the log.**
   - **Why a single read holds drive C: for about 300 ms.** Is it the read size, missing read-ahead, the cache, or the drive hold being taken across decompression or user-mode work?
   - **Who waits** behind those holds (`waiters=1`), and whether the installer's message retrieval or the desktop's ping path waits on the same drive.
   - **What the installer thread does between two message retrievals** in the 800–1069 s phase: reads, decompression, shortcut or registry calls into w32srv.
   - **The game's 5–8 s gaps.** Is it the game's own synchronous load (a long single-threaded load on the emulated CPU), or a CiukiOS wait?
2. **Fix the CiukiOS causes, as whole classes.**
   - A read must not hold the drive longer than its I/O needs.
   - Sequential reads of a large file must get read-ahead as on Windows 98.
   - No message, ping or input path may wait on a drive hold of another task.

   Decide, and record, whether any remaining gap is the program's own work. If so, show it would take under 5 s on the T23-class CPU, using the trial model figures.
3. **Host tests.** Use the storage, VFS and cache models, and the w32srv ping path:
   - a sequential large-file read pattern has bounded hold times and read-ahead hits;
   - a ping answered while another task holds a drive.
4. Write `docs/validation/fx-q3resp.md` with the analysis tables. The lead validates on QEMU with `acc-quake3`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the storage, cache, VFS and FAT host suites (sections of `scripts/test/host_kernel_tests.sh`), the w32srv and desktop ping tests, and `discover -s tests/host -p test_kernel_latency.py`, sequentially with `nice -n 19`.
- Write the report to `build/codex/fx-q3resp-report.md`.

## Amendment 1 (2026-10-30 01:38, lead): the remaining installer waits

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`, in the same worktree, after the lead commits the first round.

The report (`build/codex/fx-q3resp-report.md`, "Decisions needed") names two synchronous waits: atom saves and the PROGMAN DDE exchange. During the 800–1069 s phase, the VISE installer creates its Start-menu group and items (the `Setup`, `Extras`, `Help` and `Quake_3_Arena_Demo` windows) through DDE to Program Manager. Every DDE topic and item name is a global atom. The lead decides as follows.

1. **Atoms survive a server crash without disk barriers.**
   - Windows 98 keeps the global atom table in memory only: atoms do not survive a restart. The CiukiOS guarantee in `docs/design/execution-abi.md` ("a w32srv crash never loses an atom, and an issued atom id is never reused") concerns the w32srv **process**, not a power cut.
   - A plain write into the VFS cache survives a process crash. Therefore:
     - an atom or reservation change is written without a barrier or `fsync`, and only the changed state is written (an append-only record or the changed page), never the whole directory per atom;
     - the directory checkpoint keeps its lazy 2 s rule;
     - durability on a power cut is not required for atoms.
   - Update the paragraph in `execution-abi.md`, citing the Windows 98 atom-table behaviour (Microsoft's GlobalAddAtom documentation).
   - **Tests:**
     - a w32srv crash after an atom add, then a restart: the atom is found and its id is never reused;
     - an atom add issues no barrier;
     - 1,000 atom adds cost no whole-directory writes.
2. **Synchronous DDE runs a modal loop, as DDEML documents.**
   - While the client waits in a synchronous `DdeClientTransaction` (and in the PROGMAN exchange path), the thread keeps dispatching sent messages and the posted messages of its own windows. A ping is therefore answered, and the installer is never reported not responding while Program Manager works.
   - Keep the transaction timeout.
   - A second synchronous transaction started from inside the modal loop fails with `DMLERR_REENTRANCY`, as Microsoft documents.
   - Keep transaction ordering.
   - **Tests:** a slow PROGMAN service with pings during the wait, reentrancy refused, the timeout, and message ordering.
3. **Attribution records.** These let the lead attribute any remaining gap in `acc-quake3`. Rate-limit each kind to one record per second.
   - `[w32srv] slow-rpc op=<name> ms=<n> pid=<p> tid=<t>` for any w32srv request that takes more than 250 ms;
   - `[dde] wait topic=<name> ms=<n> result=<r>` for synchronous DDE waits over 250 ms;
   - the read size and cache hits on the existing `vfs_hold` record.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the w32srv, registry, user32, DDE and shell (PROGMAN) host tests, `test_server_turns` and `test_kernel_latency`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Append to `build/codex/fx-q3resp-report.md`.
