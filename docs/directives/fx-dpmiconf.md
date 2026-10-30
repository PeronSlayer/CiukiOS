# fx-dpmiconf: DPMI host conformance for the Apogee Sound System and DOS/4GW games

- **Written:** 2026-10-30 17:48 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks Wacky Wheels, ROTT, Duke Nukem 3D and probably Descent and Jazz (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmiconf`, branch `wt/fx-dpmiconf` from `wt/integ-beta` (`0d975ee9a`). That base contains fx-dpmilock (`[dpmi] fail` records), fx-rottirq (`irq_wait`, `perf_vector`), fx-wackyopl and fx-oplfix.

## Evidence

The calibration ran on the Beta image `bfb587cd…`. The `[dpmi]`, `irq_wait`, `perf_vector` and audio records of each run are in `build/codex/evidence/<run>-dpmi-irq.log`.

1. **Wacky Wheels SETUP** (`451c839d`): music still reports "Unknown Music error code" for SoundBlaster and AdLib. Each attempt matches exactly one failure:

   ```
   [dpmi] fail vm=1 fn=0601 bx=00000021 cx=0000e78c … si=00000000 di=00000040 error=0601 check=not_locked page=0021e000 state=resident pinned=111 limit=6144
   ```

   No 0600h fails, so the library unlocks a region that is not (or no longer) locked, and our host refuses it.
2. **ROTT SNDSETUP** (`055f47fd`) and **Duke Nukem 3D** (`009bb1cf`), both Apogee Sound System. Right after the first sound-effects playback, both log the same pair:

   ```
   [dpmi] fail vm=1 fn=000b bx=00000000 cx=0000ffff dx=0000ffff si=000010ab di=00006516 error=000b check=selector …
   [dpmi] fail vm=1 fn=0001 bx=00000247 cx=00000001 dx=00000100 si=00001026 di=00000008 error=0001 check=selector …
   ```

   Then IRQ 7 stays in service with no handler running, for the rest of the run:

   ```
   [dosvm] irq_wait … irq=7 cause=1 vif=0 pm=0 depth=0 pc=f000:00000160 ax=0100 irr=0080 isr=0080 imr=ff78 owed=0000
   [dosvm] perf_vector … path=int vector=fe calls=21079 / path=bios vector=16 calls=21036 / path=int vector=16 calls=21037
   ```

   ISR bit 7 is set at depth 0, so no further IRQ 7 is delivered, and the program waits for its sample-done interrupt forever. The cadence record shows `blocks=215 merged=215 ack_max_ms=0`.
3. **Jazz Jackrabbit** (Borland Pascal protected mode: RTM 1.1 with its 16-bit DPMI) exits with "Loader error (0025): cannot initialize". A run with the `[dpmi]` records is in progress; treat it as the same class until shown otherwise.

**Sources.**
- **Apogee Sound System:** its source is public in the Apogee ROTT source release (GPL), under `audiolib/` (`blaster.c`, `dpmi.c`, `irq.c`, `multivoc.c`, `dma.c`). Read how it locks and unlocks (`DPMI_LockMemory`/`DPMI_UnlockMemory`), how it installs and restores its IRQ handlers (`IRQ_SetVector`/`IRQ_RestoreVector`, DPMI 0204h/0205h, real-mode callbacks), and when it calls 000Bh and 0001h.
- **Behaviour to match:** the DPMI 0.9 specification, DOS/4GW's and CWSDPMI's documented behaviour, and the Windows 98 VMM DPMI host.

## Scope

1. **0601h on a region whose pages have a zero lock count.** Determine what the DPMI 0.9 specification, the Windows DPMI host and CWSDPMI return. A host that tolerates the unlock returns success and leaves the pages pageable. Match that, with the source recorded. Also check that a 0600h of the same region by the same client nests properly across 16-bit counts.
2. **000Bh with selector 0, and 0001h on selector 0247h.** Find in audiolib or DOS/4GW why they are called: selector 0 could be an uninitialised variable or a "free if allocated" path. Make our host return exactly what the specification and the reference hosts return. In particular, 0001h must work for any LDT descriptor the client allocated through 0000h, including ones DOS/4GW allocated on the client's behalf, and fail only on selectors the client does not own.
3. **IRQ 7 left in service.** Find why ISR bit 7 stays set at depth 0 after these calls.
   - Candidates: the hardware interrupt was delivered to a protected-mode handler that the failed calls left invalid or not installed, so the program's EOI never ran; or our host consumed the IRQ through the default reflection without the guest's EOI.
   - Make delivery follow the specification for every installed or restored vector (0204h/0205h, 0200h/0201h, real-mode callbacks): exactly one handler sees the interrupt, and an invalid handler can never leave the PIC in service.
   - The `owed` and `depth` bookkeeping must stay consistent.
4. **Reproduce.** Write an independent probe (no game bytes) that follows audiolib's sequence: lock, install handlers, play one DMA block with an IRQ 7 EOI, then the 000Bh/0001h calls, the handler restore and the unlock. It must fail before the fix (the 0601h error, IRQ 7 stuck) and pass after. Add a 16-bit RTM-style client probe if the Jazz records arrive in time.
5. **Tests.** The probes, then run sequentially with `nice -n 19` and leak detection:
   - `bash scripts/test/host_kernel_tests.sh --dosvm` (DPMI tests included);
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-dpmiconf-report.md`. The lead reruns the titles on QEMU.

## Amendment 1 (2026-10-30 17:56, lead): Descent's lock with a negative length

Descent shareware 1.4 (DOS/4GW, HMI SOS) on `bfb587cd…`, run `0f71f17d` (records in `build/codex/evidence/0f71f17d-dpmi-irq.log`), still prints "SOUND: Error locking midi callback function!". The failing call:

```
[dpmi] fail vm=1 fn=0600 bx=00000021 cx=0000169c … si=0000ffff di=0000fffc error=0600 check=range page=00211000 state=resident
```

- **The call.** Base 0021169Ch, size FFFFFFFCh (−4), likely `end_func - start_func` with the end symbol linked before the start.
- **Wrapped arithmetic.** With 32-bit wraparound, base + size − 1 = 00211697h, inside the same page. A host that computes the page range modulo 2³² locks one page and succeeds.
- **Windows 98.** Descent runs in a Windows 98 DOS box, so the Windows host must not fail it.
- **What to do.** Research what the Windows VMM DPMI host, CWSDPMI and DOS/4GW's own host do with such a length (wraparound, clamp, or zero-length success), record the sources, and make 0600h/0601h match. The same rule applies to 0601h, 0602h and 0603h.
- **Probe.** Add Descent's exact call to the probe.

Also expected in every run: 0A00h and 0506h return "unsupported". Confirm that Windows 98 also does not support them, or implement them where Windows does: 0506h/0507h are DPMI 1.0 page attributes, and 0A00h is the vendor API entry. Unsupported must use the documented error code.
