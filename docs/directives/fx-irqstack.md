# fx-irqstack: the Apogee Sound System's IRQ handler page-faults on the stack the DPMI host gives it

- **Written:** 2026-10-31 05:06 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Blocks:** Duke Nukem 3D and Shadow Warrior gameplay, and very probably the Rise of the Triad install. All three use the same sound library.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-irqstack`, branch `wt/fx-irqstack` from `wt/integ-beta`. It contains fx-dosvm-beta1's `[dpmi] exception` and `exit_in_irq` records.

## Evidence

Both runs are on Beta image `f3fbac42` (QEMU `qemu-t23`). The run directories are under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.

- **Duke3D, run `d2fd39d3`:**
  ```
  [dpmi] exception vm=1 client=1 n=0e error=00000006 cs=01f7 eip=0027aee8 ss=024f esp=f0200760 depth=2 irq=7 isr=0080 handler=0117:00000454 default=0 code=8955f48955ec
  ```
- **Shadow Warrior, run `a0cd4f68`:**
  ```
  [dpmi] exception vm=1 client=1 n=0e error=00000006 cs=01ef eip=002ec89d ss=0247 esp=f0200760 depth=1 irq=7 isr=0080 handler=00ff:00000454 default=0 code=8955f48955ec
  ```

**What the records show.**
- In both games the faulting bytes are `mov [ebp-0Ch],edx; mov [ebp-14h],edx`: the stores of the IRQ7 handler's prologue.
- Both use the same ESP, `f0200760`, and the fault is #PF error 6, a user-mode write to a not-present page.
- The client's exception handler then prints its error through INT 10h and exits inside the handler (`[dpmi] exit_in_irq ... irq=7`), so IRQ7 is never EOIed. The `000Bh`/`0001h` failures that follow are DOS/4GW cleanup, not the cause.

**The host stack is the suspect.** The handler runs on the stack the host chose for a hardware interrupt reflected to a 32-bit protected-mode client. Possible causes:
- the locked stack's selector base, limit or B bit;
- its pages, not mapped, or mapped lazily without the host resolving its own fault;
- an ESP high word kept from another context.

**DPMI 0.9 rule.** For hardware interrupts the host switches to a locked protected-mode stack of at least 4 KiB, unless the client is already on it. The client must be able to use it with its own bitness. Windows 98's host provides that stack resident.

## Scope

1. **Find the stack and fix it.** Find where the host builds the stack for a reflected hardware interrupt to a 32-bit client: the `hstack`, `DPMI_HSTACK_BYTES` and the interrupt reflection path. Explain `esp=f0200760` with SS `024f`/`0247`, and fix the stack so that:
   - its pages are present and locked for the whole frame, including the handler's locals below ESP;
   - the selector's base, limit and B bit match a 32-bit client;
   - ESP is valid for that selector.

   Compare with the DPMI 0.9 specification, the Windows 98 DDK, HDPMI and DOSBox-X's host behaviour, and record the sources in `docs/validation/fx-irqstack.md`.
2. **Reproduce first.** Write a host test before the fix: a 32-bit DPMI client installs a protected-mode IRQ7 handler that builds a normal C frame (push ebp; mov ebp,esp; sub esp,N; stores through EBP), then an IRQ7 is delivered while the client runs. It must fault on the current code and pass after the fix. Add a 16-bit client variant.
3. **Audit the class.** Check the same stack for every reflection path: IRQ0, IRQ1 and the SB IRQ, nested interrupts at depth 2 and above, real-mode callbacks, and exceptions delivered to client handlers.
4. **Verification.** Run with `nice -n 19` and leak detection:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `run_file_api.sh`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files. A scratch copy of an archive from `build/downloads/dos-titles/` is allowed for a replay; delete it afterwards.
- Write the report to `build/codex/fx-irqstack-report.md`.
