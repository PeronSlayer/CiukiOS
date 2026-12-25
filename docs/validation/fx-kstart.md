# Kernel workers created but never started (fx-kstart)

Research and implementation record, 2026-12-06. The audit table, the exact
host commands and their exit codes are in `build/codex/kstart-report.md`.

`task_create_kernel` and `task_create_user` (`src/kernel/core/task.c`) return
a task in `T_BLOCKED`. Only `task_start` queues it. fx-hlblack3 found the
pointer worker had never run for this reason. The class audit covers all 69
creation sites in `src/kernel`. Four more workers had the same defect:
`gameport`, `joystick-settings`, `floppy` and `lpt-pnp`. All four are now
started. Four failure paths left a created task blocked forever: `pager`
(when `pagerman` fails), `vm-cdread` (when `vm-cdaudio` fails), the USB
service threads (when one creation fails) and `power-quiesce` (when the
owner slot is refused). They now reap the task with `task_kill` and
`task_reap`, as `biosvm.c` and `fwinput_adapter.c` already did.

## Primary sources

* Linux v6.12 `drivers/input/gameport/ns558.c` (`ns558_isa_probe`). It
  presence-tests a legacy port (write/read of the low axis bits, at least one
  bit falling within 1000 reads after a trigger, then stability after 3 ms).
  On failure it releases the region with `-ENODEV`.
  <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/gameport/ns558.c>
* Linux v6.12 `drivers/input/joystick/analog.c`. It uses
  `ANALOG_MAX_TIME 3` ms and a poll interval of 10 ms. `analog_cooked_read`
  disables interrupts only around one read and clock sample, never for the
  whole 3 ms. `analog_connect` fails when no axis responds.
  <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/joystick/analog.c>
* Linux v6.12 `drivers/input/gameport/gameport.c`. The poll timer runs only
  while `poll_cnt` is held (`gameport_start_polling` and
  `gameport_stop_polling`, called from `analog_open` and `analog_close`).
  <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/gameport/gameport.c>
* Linux v6.12 `drivers/block/floppy.c`. `config_types` takes drive types
  from CMOS. `get_fdc_version` returns `FDC_NONE` when there is no
  controller. Runtime timeouts reset and retry the controller.
  <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/block/floppy.c>
* Linux v6.12 `drivers/parport/parport_pc.c`. `parport_pc_pnp_probe` needs
  port 0. Port 1, the IRQ and the DMA channel are optional. When the control
  and data registers do not hold a written value,
  `parport_SPP_supported` reports no port, and the regions are released.
  <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/parport/parport_pc.c>
* Windows 98 Resource Kit:
  * Chapter 28, "Configuration Manager" (`wrkc28_6.htm`, lines 12–24): bus
    enumerators build the hardware tree from firmware and bus data.
  * Chapter 28, the virtualization driver (`wrkc28_3.htm`, line 97): an
    MS-DOS game reads the game port's I/O ports, and the access is trapped.
  * Chapter 30 (`wrkc30_3.htm`, line 75): VxD minidrivers connect
    `Vjoyd.vxd` with the game ports.
  * Chapter 5 (`wrkc05_3.htm`, line 42): detection of BIOS serial and
    parallel ports.
* [fx-kstall](fx-kstall.md): a kernel safe point at least every 1 ms, and no
  long port polling with interrupts off.

## Decisions

| Area | Decision |
| --- | --- |
| Class guard | Static scan `tests/host/test_kernel_task_start.py`, not a `task_create_kernel_started` helper. Many correct sites must publish the handle or create a group before the start: `fwinput`, `biosvm`, `usb_core`, `pager`, `dosvm`'s `owner_publish`, ndis. A default-started helper cannot serve them, and it would not stop a new direct call. The scan checks every call. It finds the four defects on 370c20f90 and nothing else. Four documented starters (idle, dosvm, ndis, probes) are listed with a proof regex, and a stale entry fails. |
| Runtime record | `[kstart] blocked_before_first_run` comes from `core/task_scan.c` and is driven by the 2 s hungtask scan. It reports kernel tasks in `T_BLOCKED` whose switch frame still returns to `task_first_entry`, the same proof as `task_references`. It starts at 30 s of uptime and always emits one pass (`count=0` included). Further passes come only when the count changes, at least 60 s apart, and at most four per boot. It is diagnostic only. |
| Game port sampling | Interrupts stay enabled. A `kpreempt_point` runs at least every 1000 PIT input clocks (838 µs) or 512 reads. If another task ran there (the next read is more than 100 µs later), the sample is abandoned with `-EINTR` and the port is not accessed again. Such an abandoned sample is not a timing fault: there are two quick retries, then the normal cadence. A borrowed audio port withdrawn during the safe point stops without another callback. |
| Missing game port | A floating 201h, or a port with nothing connected, costs one detection pass (at most 3 ms, with safe points). Rediscovery then runs only while a client reads joysticks (grants, the Win32 joystick call, the DOS VM's virtual 201h and INT 15h/84h), for 5 s after the last read. This follows Linux `poll_cnt` and Windows 98 application-driven polling. A connected stick is still sampled every 20 ms. |
| Floppy | BDA equipment and CMOS 10h are read in `floppy_init`. With no configured drive, no worker is created and one record is written. The ACPI inventory gives every IRQ resource its descriptor flags (ISA `IRQNoFlags` = 7) and marks the record `ROUTING_UNQUALIFIED`. The old check skipped flagged resources and required `DISCOVERED`, so every described controller was refused. The same rule as the COM owner now applies: the legacy route (3F0h–3F5h and 3F7h, edge active-high exclusive IRQ 6, DMA 2) in a `DISCOVERED` or `ROUTING_UNQUALIFIED` record. Every exit writes the `[floppy] result=` record. The firmware wait uses 10 ms steps with the same 3 s bound. |
| LPT PnP | Same flag fix: only an ISA IRQ (flags 7) is used, for ECP DMA. Any other IRQ form keeps the port as polled SPP without DMA, where before it discarded the whole record. A port that reads all ones on both control and data is absent: no write is made and the claims are released, where before it was quarantined with the claims retained. One record per PnP device and a summary are written. The firmware wait uses 10 ms steps with the same 30 s bound. |

## Remaining

* `lpt-pnp` returns after discovery. A failed floppy attach returns too. They
  stay zombies with their 32 KiB stack, like the other one-shot workers. This
  costs the same as the never-run task held before. No generic reaper for
  kernel zombies exists.
* The `joystick-settings` worker wakes every 250 ms with or without a stick.
  Each pass is cache-only, and storage is touched only when a record is
  dirty.
* A native 201h claim may precede an ISA sound card driver's claim of the same
  port. This ordering existed in the design before; it only becomes live now
  that the worker runs. Not changed here.
* Hardware confirmation of all of the above is needed on the trial machine.
  The records are listed in the report.
