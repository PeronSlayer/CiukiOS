# fx-jazznp: Jazz Jackrabbit sometimes exits right after a segment-not-present fault of Borland RTM

- **Written:** 2026-10-31 19:20 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-jazznp`, branch `wt/fx-jazznp` from `wt/integ-beta`.

## Evidence

The runs are Jazz Jackrabbit gameplay calibrations on Beta image `ee36794b`, under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`. Of 7 runs, 3 fail: `a99e03ba`, `78cd2fa9`, and `17d4edfd` (whose directory has been removed). Run `53daf74a` reaches Diamondus level 1, so the game itself works since fx-dpmi21 and fx-modex.

In the failing runs, `JAZZ.EXE` returns right after the ninth demand-load fault of Borland's RTM, before any key is pressed. From `78cd2fa9/serial.log`:

```
[dpmi] exception vm=1 client=1 n=0b error=0000026c cs=00b7 eip=0000362a ss=025f esp=00001fa6 depth=0 irq=-1 isr=0000 handler=00b7:00009576 default=0 code=c45ef626c747
[dosvm-window] video vm=1 gen=8048 vbe=0 width=640 height=400 text=1
[console] dosbox: program returned vm=1 generation=8048 early=0
```

- **The faulting instruction.** It is `les bx,[bp-0Ah]`, loading selector 026C. RTM's #NP handler (`00b7:9576`) loads the segment and restarts it.
- **The passing runs** go through more faults of the same kind.
- **No failure record.** There is no `[dpmi] fail` record.

## Scope

1. **Reproduce on the host** RTM's demand-load sequence. Use Borland's RTM/DPMI16BI behaviour, documented in Borland's "DPMI 16-bit programming" notes and in the DPMI 0.9 specification sections on exception handlers and descriptor management (0007h/0008h/0009h, 000Bh/000Ch). The sequence is:
   - #NP on a not-present LDT descriptor;
   - the client handler marks the descriptor present (function 0009h or 000Ch), maybe after allocating DOS memory or reading from the EXE;
   - the handler returns through the DPMI exception frame;
   - the faulting LES is restarted.

   Interleave the boundaries that make it intermittent:
   - an IRQ (timer, keyboard) arriving during the handler or exactly at the restart;
   - a host single step (fx-tfleak tokens);
   - fx-irqstack's ESPFIX return to a 16-bit stack (`ss=025f`, 16-bit);
   - a demand-load handler that itself issues INT 21h reads (fx-dpmi21 translation);
   - a nested fault.
2. **Find why the program terminates.** Candidates:
   - the exception frame's return CS:EIP or SS:SP or flags corrupted at a 16-bit return;
   - a descriptor cache not refreshed after 000Ch;
   - a stale selector in DS/ES or FS/GS after the handler;
   - the error code (selector plus EXT bit) given wrongly;
   - the handler's own IRET path when an IRQ was reflected meanwhile.

   Fix it in the DPMI host.
3. **Tests.** Write a host test that runs a 16-bit client through repeated #NP demand loads with IRQs injected at every boundary. It must fail before the fix (if the race is reproducible) and pass after. Then run, with `nice -n 19`:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files. A scratch copy of the shareware archive (`build/downloads/dos-titles/`, read-only) may be traced outside the repository and deleted afterwards.
- Write the report to `build/codex/fx-jazznp-report.md`.

## Lead decision (2026-10-31 20:44)

The implementer did not reproduce the exit on the host. Five checks found no defect:
- the install trees of the failed runs match the archive;
- 110 RTM demand loads were replayed on the production monitor, on both guests;
- about 150 timing variants were run;
- 15,552 runs of the RTM protocol at every IRQ boundary pass;
- the two failed runs' overlays were checked.

The change is merged as diagnostics only. The first record of each exception vector is always written, every record carries `suppressed=`, and every client termination prints `[dpmi] exit ... code= exceptions= suppressed= last=`.

Two causes stay open:
- **fx-raptorkbd's class:** a forced IF inside a CLI region traced since its CLI. fx-raptorkbd's fix is integrated alongside, and RTM's loader runs such regions.
- **The host RAM fault:** run `17d4edfd` was among the runs rerun after page-cache eviction.

The Jazz calibration is rerun on the next image. If it fails, the `[dpmi] exit` record names the cause and the directive is reopened.
