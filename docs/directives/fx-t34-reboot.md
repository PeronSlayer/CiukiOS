# fx-t34-reboot: a remote restart from the desktop hangs on the T23 after the storage shutdown

- **Written:** 2026-11-10 09:05 by the lead. **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-t34-reboot`).
- **Implementer:** Claude agent (Opus), host tests only; no QEMU, no image builds, no commits.

## Evidence (T23, 2026-11-10, network logs in `legacy/local/physical/242560ce/net/`)

- Three `ciuki-reboot` requests over SSH from a logged-on desktop session (the update lane: stage, then
  restart). Two hung, one restarted. Hangs: base `6413fdaf` boot 3 (requester pid 39) and `05314a58` boot 7.
  Success: `9cc5e956` boot 5. The machine stays on the last frame (logon "welcome" screen); no ping;
  only a 5 s power-button off recovers it.
- The power sequence is identical in all three up to the last durable record, in the next boot's
  `[prevboot] [blackbox]` lines:
  `end session=1 not drained: DOS VMs or Win32 session objects remain` → `end attempt=1 ... retained=1` →
  `[storage] shutdown requested` → (`[pager] shutdown ... result=0`) → `[storage] shutdown complete`.
  Nothing later is durable (the disk is stopped), and the netlog stops after its 1 s flush.
- The apply boot's own restart (`fs/update_boot.c` → `kernel_reboot`, few devices active) always restarts.
  In QEMU (`img34u-split-e2e.sh`) every remote restart worked.
- The T23 has no usable UART in this configuration (`[serial] kernel_probe result=3 base=0000`).
- After a hang plus power-off, the next boot found the display attempt marker and turned acceleration off
  (`[accel] attempt retained`): the hang left an attempt file non-empty. Check whether the shutdown path
  should clear or close the attempt markers before the point of no return, as an orderly shutdown.

## What to do

1. **Research first.** Read the code after `[storage] shutdown complete`: `core/power.c power_sequence`
   (netlog flush, `bootstat_clean_shutdown`, `power_devices_quiesce_terminal`, the refusal path,
   `kernel_reboot_pci_only`, `kernel_reboot`) and every device's terminal quiesce: Savage display/engine,
   NIC (incl. the new `budget_poll` fallback), AC'97 audio, ATA, USB, timers. Also read `core/reboot.c`.
   Find every wait that can be unbounded with interrupts off or on a device that no longer answers.
   Compare the reset order with Linux `arch/x86/kernel/reboot.c` (default order, `reboot=` types, ACPI
   FADT RESET_REG, 0xCF9) and Windows 98 behaviour. Record the sources.
2. **Make the end deterministic.** A restart past the point of no return must always reset:
   - every terminal quiesce step bounded in time, with a logged refusal instead of a hang;
   - a final reset path that cannot stay in a loop: hard reset first when an Intel bridge is present, if
     your research supports that order for ICH3-M/i830 class machines; the 8042 pulse; the triple fault;
   - a hardware watchdog of last resort, if the T23's chipset offers one (ICH TCO), only if documented.
3. **Make the hang visible next time.** Before the disk stops, record which quiesce step is about to run
   in a place the next boot can read (CMOS NVRAM byte, blackbox, or a pre-written record), and print it at
   the next boot (`[power] previous shutdown stopped at stage=...`).
4. **Attempt markers:** an orderly restart must leave no "attempt in progress" marker behind; a hang
   during shutdown must not count as a failed acceleration attempt.
5. Host tests for each change (power, reboot and display attempt suites already in `tests/host`);
   keep `scripts/test/host_kernel_tests.sh` groups green for the files you touch.

Report: `build/codex/fx-t34-reboot.md` in the worktree (findings with file:line, the research links, the
changes, the tests and the exact log lines the next T23 restart should print).
