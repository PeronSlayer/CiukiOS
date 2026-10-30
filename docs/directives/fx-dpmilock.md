# fx-dpmilock: Wacky Wheels' sound library cannot lock its memory (DPMI 0600h)

- **Written:** 2026-10-30 13:33 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-install-wacky and acc-dos-wacky (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmilock`, branch `wt/fx-dpmilock` from `wt/integ11b` (`b90b831c5`).

## Evidence

fx-wackyopl (`build/codex/evidence/fx-wackyopl-report.md`) disassembled Wacky Wheels' SETUP.EXE, which is DOS/4GW with the Apogee Sound System. Archive: `build/downloads/dos-titles/1wacky.zip`, read-only; never copy its bytes into tracked files.

- **Where music initialization fails.** It calls a DPMI locking prerequisite first (file offset 41AFCh, then 42710h → 42818h): INT 31h AX=0600h (lock linear region) on its code region C620h..C6A4h before relocation, with BX:CX the address and SI:DI the length.
- **What the failure produces.** A failed lock sets music error 6 (41B09h); so can the FM-specific memory lock (41D6Ch → 4A044h). The formatter knows codes -2..4, so 6 prints "Unknown Music error code".
- **Both choices fail.** SoundBlaster and AdLib music both fail there, before any FM write, on image `b4221412…`, run `eeadf814`.
- **What the drop to real mode is.** It is only the error dialog's keyboard wait (AH=08h → INT 28h idle).

Our DPMI host's 0600h is `paging_service()` in `src/kernel/vm/dpmi.c` (about line 567). It refuses when:
- `range()` fails;
- any page fails `page_valid()`;
- a page's lock count is 255;
- `dosvm_pool_pin()` fails.

The logs do not show which, nor the address and length.

**Windows 98:** the DOS box's DPMI host (VMM) honours 0600h for any committed linear range of the client, up to the lockable-memory limit. DOS/4GW running under Windows locks its sound buffers and handlers this way, and Wacky Wheels' music works there.

## Scope

1. **Attribution.** Add a bounded, rate-limited `[dpmi] fail` record for every INT 31h function that returns CF=1. It names:
   - the function, the inputs (BX:CX and SI:DI for 06xxh);
   - the error code;
   - which check refused it: `range`, `page_invalid` with the first invalid page and its state, `lock_saturated`, or `pin_failed` with the pool's pinned/limit counts.

   It runs on ordinary boots, without the verbose flag, so a calibration run shows it.
2. **Reproduce.** Run Wacky Wheels' SETUP in a host harness through the production VM path, DOS/4GW included, to the music initialization; the unified file harness or the dosvm harness can run DOS/4GW. Use a scratch image built from the local archive under `build/`, never committed. Capture the exact 0600h call and why it is refused. If SETUP cannot run on the host, write an independent DOS/4GW-style LE probe (no game bytes) that locks a code region and a data region the way the Apogee Sound System does, including locks of regions in memory DOS/4GW allocated with 0501h and in its relocated code object.
3. **Fix the class.** 0600h/0601h must succeed for every committed range of the client: memory from 0501h, the LE objects DOS/4GW maps, the client's selectors' linear bases, and conventional memory below 1 MiB. Lock counts nest. The pin limit must be sized to Windows 98's model, which the f0-42 Win98/ME memory contract records: lockable memory is a fraction of physical memory, not a small fixed pool. Measure the current limit on the qemu-t23 profile (512 MiB) and record it.
4. **Tests.** The probe from scope 2 must fail before the fix and pass after. Then run sequentially with `nice -n 19` and leak detection:
   - the dosvm section of `scripts/test/host_kernel_tests.sh` (DPMI tests included);
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-dpmilock-report.md`, with the exact refused call, the cause with file:line, and before and after results. The lead reruns Wacky Wheels on QEMU.
