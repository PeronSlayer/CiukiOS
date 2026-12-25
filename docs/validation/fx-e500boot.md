# fx-e500boot: the trial disk hangs before the desktop on a Compaq Armada E500

Directive `docs/directives/fx-e500boot.md`, base upd13g (7bef4623c). Written 2026-12-04.
The hardware logs are private (`legacy/local/physical/e500-2026-12-04/`); only the record
grammar and counts are quoted here.

## Facts read from the logs

- Black box of the failed boot: 428 records `[sched] donation_cycle waiter=8 owner=8`, one per
  second (the record is limited to one per second, `sync.c` `donation_cycle_record`).
- `[storage] writer_stall ... stage=census wait=lock:probes#8 namespace=probes#8 ns_held=1 op=lookup
  site=native` and `writer_stall drive=C state=reserved hold=probes#8 op=lookup ... queued=1`,
  every 10 s from 65 s to more than 155 s.
- The next boot's `[bootstat] ... previous_failed=1 failures=1 blamed=0x1`: only the display class
  was open, so the boot task had finished `drivers_init` (its last step opens that class,
  `fbdev_accel_schedule`) and was in `supervisor_bootstrap`.
- The disk log of the failed boot ends at the first 2 s CPU window: the storage writer needs the
  namespace and never got it again. Nothing after that point reached the disk; the black box ring
  (about 400 lines) kept only the last minutes.
- The PC Card records are complete for both sockets (TI bridge 0e11:b121, "no PCI IRQ, CardBus
  support disabled for this socket", ISA IRQ mask 0x06a8, the eight resource probes of each
  socket). They are the messages and the order of Linux `yenta_socket.c` and `rsrc_nonstatic.c`
  for a bridge without a PCI interrupt; the four PC Card tasks were alive in the CPU window.

## Cause

The boot task waited for the namespace lock it already held.

Call chain (file:line at upd13g):

1. `probes_main` `src/kernel/probes/probes.c:1110` -> `supervisor_bootstrap`
   `src/kernel/proc/supervisor.c:398` -> first image open -> `image_snapshot_open`
   `src/kernel/proc/fdtable.c:1522` (`vfs_lock(s->vfs,0)`), path resolution.
2. `child_lookup_namespace` `src/kernel/proc/posixpath.c:661` tags the hold `lookup` / `native`
   (the tags in the stall record) and creates the namespace node: `node_entry`
   `posixpath.c:379` converts the entry's FAT stamp with `clock_fat_utc`.
3. `clock_fat_utc` `src/kernel/proc/clock.c:151` -> `timezone_local_utc` ->
   `tz_snapshot` -> `tz_load` `src/kernel/proc/timezone.c:60`: the zone was not loaded yet, so it
   read `clock.cfg` there: `timezone_store_read` -> `clock_store_read` -> `clock_table`
   `src/kernel/proc/setup_clock.c:45` -> `vfs_table_init` `src/kernel/fs/vfs.c:1936`
   `vfs_lock(v,0)` -> `namespace_take` `vfs.c:201` `fs_lock_take(&v->lock)`.
4. `fs_lock_take` `src/kernel/fs/fs_port.h` waits for its ticket in one-second slices for ever;
   the lock's wait queue is owned by the waiter, hence `donation_cycle waiter=8 owner=8`
   (`src/kernel/core/sync.c:738-739`).

Why only on this machine: `file_clock_start` (`clock.c:62`, called from `init.c:330` after the
volumes are mounted) loaded the zone only through `file_clock_rtc_offset_at`, and only when the
RTC sample was valid (`clock_source.source`). With an invalid sample (`fs_rtc_decode`: the VRT bit
of register D clear, a field out of range, or no stable sample in 100 ms) nothing loaded the zone
before the first path lookup. The trial machine and every QEMU profile have a valid RTC, so the
load always happened at boot, outside every lock.

The E500 log has no record of its RTC sample; that condition is the only one under which the code
reaches the chain above, and the static search below found no other path from a lookup to a
nested namespace acquisition. The new boot record `[time] step=boot rtc_valid=... clock=...`
states it on the next boot.

Reproduction on the host model (`tests/host/proc/localtime_test.c` `test_invalid_rtc`, real
FAT/VFS/namespace code): with an RTC that gives no sample the old code reads the store zero times
at boot and once during the first lookup and stat, with the namespace lock held
(`reads=1 locked=1`). In the kernel that read is the self-wait.

## Sources

- Motorola MC146818A data sheet, register D bit 7 (VRT, "valid RAM and time"); Linux v6.12
  `include/linux/mc146818rtc.h` `RTC_VRT`
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/include/linux/mc146818rtc.h). A machine
  whose CMOS battery is flat or whose clock was never set reads VRT clear.
- Microsoft, SetLocalTime: "The system uses UTC internally"
  (https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime);
  Microsoft, File Times: FAT records local time
  (https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times). Windows 98 starts with
  the BIOS default date on such a machine; the zone setting comes from the registry and does not
  depend on the clock being valid. Windows 9x V86 DOS sessions and NT NTVDM are not involved.
- Linux v6.12 `drivers/pcmcia/yenta_socket.c` (`yenta_probe`: "No IRQ or request_irq failed.
  Poll", `poll_timer` every HZ; "no PCI IRQ, CardBus support disabled for this socket.";
  `yenta_get_socket_capabilities`: "ISA IRQ mask 0x%04x, PCI irq %d")
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c),
  `drivers/pcmcia/ti113x.h` ("TI: no PCI interrupts. Fish. Please report."),
  `drivers/pcmcia/rsrc_nonstatic.c` (`do_io_probe`, `do_mem_probe`: "cs: IO port probe",
  "cs: memory probe"). The port in `src/kernel/drivers/pcmcia/` keeps this path unchanged.
- Linux v6.12 `arch/x86/pci/irq.c` `pirq_piix_get` ("The Intel PIIX4 pirq rules are fairly
  simple: pirq is just a pointer to the config space")
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/pci/irq.c).
- Linux v6.12 `sound/pci/es1968.c` `snd_es1968_chip_init`, `snd_es1968_reset`,
  `snd_es1968_start_irq`, `snd_es1968_interrupt`
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/pci/es1968.c).

## Decisions

1. `clock.cfg` is read at explicit load points only: at boot (`timezone_load`, called by
   `file_clock_start` whatever the RTC sample is) and at the service entries (`tz_enter`,
   `file_clock_rtc_offset_at`), all in task context with no filesystem lock. The conversions
   (`timezone_offset_at`, `timezone_local_utc`, `file_clock_rtc_offset`, `timezone_env`) never
   read the store; before the load they answer the default rule (UTC), which is what a failed
   read already left. This removes the whole class for this helper: the same lazy read was
   reachable from `px_stat_locked`, `px_file_info_get_locked`, directory listing
   (`posixpath.c:3351`, `3369`), the Win32 file-time calls, the FAT stamp clock and the
   FILETIME conversions of the read-only providers (`fs_port.c:165`, `195`).
   A machine with an invalid RTC keeps its configured zone (it had UTC before, when it booted at
   all); the unset-zone migration still needs a valid RTC, because its bias comes from the RTC's
   wall time.
2. A filesystem lock is not recursive and only its holder releases it. A task that asks, with
   no deadline, for a lock it holds (`fs_lock_take`: `vfs_lock`, the cache and queue locks) now
   stops the kernel with a named panic (`fs: recursive lock rank= drive= task= site=`, preceded
   by `[storage] lock_recursive ... mode=fifo`), on the contended path only, as `kmutex_lock`
   already does for its class (`mutex: recursive acquisition`). Before, the task slept for ever
   with the lock held, every later storage request queued behind it, and nothing named the
   place. A request bounded by its own deadline (`fs_lock_take_request`, `vfs_admit`) still ends
   with its error at the deadline; it is only recorded (`mode=request`). The panic is a change
   of failure mode for a state that cannot recover; it is listed for the lead's confirmation.
3. A wait on any other owned queue by its owner is named once a second:
   `[sched] self_wait task=<name>#<id> site=<caller> kind=<HT_WAIT class>`, beside the existing
   `donation_cycle` record (unchanged grammar).
4. `[time] step=boot rtc_valid=<0|1> clock=<rtc|build_epoch>` is recorded at every boot.

## Audit of the class

Method: a call graph of `src/kernel` (function definitions and direct calls; third-party driver
trees excluded) searched for paths from code that runs with the namespace held (every `*_locked`
function of `fs/`, `posixpath.c` and `fdtable.c`, every `fat_*` entry, and every call made
between `vfs_lock` and `vfs_unlock` in any function: 598 roots, 2043 functions reached) to
`vfs_lock`, `vfs_admit`, `path_lock*`, `vfs_table_init/open/destroy`. Calls through function
pointers (provider and driver operation tables) are not followed.

- The time-zone load: the only path from the boot task's work. Fixed (decision 1).
- Designed release-and-retake sequences, checked by reading: `reserve_paths`,
  `vfs_file_wait_locked`, `wait_unturned`, `warm_sector`, `guard_lock`, `vfs_turn_take_locked`,
  `watch_scan_yield`, `vfs_read_identity_lent_locked`, `px_unlock`/`px_relock` (OWNER store),
  `image_fat`. No defect.
- `byte_io` copies to the caller under the namespace lock; a fault in a file-backed view would
  take the lock again (`section_page_fill`). Already excluded: the output pages are pinned before
  the lock (`output_pin`) and `resolve_page` refuses a section fault under a preemption hold
  (`uaddr.c`, `-EBUSY`). No defect.
- Open candidate, not changed: `w32_file_sync` (`proc/win32/sections.c:279`) runs with the
  namespace held and drops its iteration reference with `w32_release`. If another thread closed
  the last handle and view of that section while `section_flush` was in its I/O phase, this
  release is the final one and `w32_retire` -> `file_description_close` (`fdtable.c:173`) or
  `backing_detach` (`fdtable.c:1257`) takes the namespace again. It needs two threads of one
  Win32 process and is not a boot path; with decision 2 it would stop with the lock and caller
  named. It needs its own directive.
- Other boot-time waits of the probe task (`bootstat` and keyed-attempt guards, which are held
  across raw sector I/O) take no filesystem path and are released on every return.

The hung-task scan did not report the wait: the task woke every second to wait again, so it was
never blocked for the 120 s threshold. Decision 2 covers filesystem locks; decision 3 gives the
other owned queues a record.

## PC Card and PCI interrupt routing on this machine

The PC Card path is not part of the hang. The log shows a second fact: no PCI interrupt was
qualified on this machine (`[net] driver=e100 ... irq=11 mode=poll`, bridge "PCI irq 0").
`pci_irq_routed` (`src/kernel/core/pci_irq.c:65`) accepts a line only with the ELCR level bit,
a PIIX/ICH router and a `$PIR` entry whose link is 0x60..0x63 and whose routing register holds
that IRQ. Linux uses the BIOS-assigned `PCI_INTERRUPT_LINE` of the bridge and of the NIC without
such a proof; with it this machine's CardBus sockets and its NIC interrupt work under Linux.
The log does not contain the `$PIR` table, ELCR or the PIIX4 registers 60h..63h, so the failing
condition cannot be named from it. Not changed here; the facts to collect are listed in the
report.

## ESS Maestro-2E: `error=-16 reason=firmware_link_dependency`

A defect of ours. `maestro_prepare` (`src/kernel/drivers/maestro.c`) refused the device when the
firmware had left any of: ASSP_CONTROL_B bit 0, ASSP_CONTROL_C bits 0 or 3, ring bus control B
bit 5 (second codec), or a host interrupt source other than DSIE and ClkRun. Linux `es1968.c`
has no such refusal: `snd_es1968_chip_init` writes ASSP_CONTROL_B 0, ASSP_CONTROL_A 3,
ASSP_CONTROL_C 0 ("Disable ASSP, ASSP IRQ's and FM Port") unconditionally, clears only the SPDIF
bit of ring bus control B, and `snd_es1968_start_irq` writes the whole host interrupt mask. The
refusal predates the owner's driver method of 2026-11-10 (rules 1 and 2); fx-trust-hw converted
this driver's clock refusal the same way (`maestro_clock_gate`).

Change: `maestro_firmware_gate` (off by default) keeps the former refusal for the fixtures.
Without it the driver saves ASSP_CONTROL_A/B/C and the host interrupt mask, writes the three
ASSP controls in Linux's order, leaves the host interrupt mask at zero until its playback timer
sets DSIE, logs the firmware's values once (`[audio] maestro firmware state assp=../../.. ringb=
hirq= taken over (es1968.c chip_init)`), and restores them at release with the ring bus and
configuration words it already restored.

Kept from the existing design, not Linux: no reset pulse (`snd_es1968_reset`), no AC'97 reset
GPIO sequence, and the APU-activity refusal (`firmware_engine_active`), which this machine did
not hit. Not ported: the hardware volume interrupt source (`ESM_HIRQ_HW_VOLUME`,
`es1968_update_hw_volume`); the source stays disabled, so the volume buttons do not reach the
mixer through this chip.

The log does not say which of the four conditions the firmware left set; the new record does.
No Maestro hardware evidence exists for this change: the device model
(`tests/host/audio/maestro_test.inc`) is the only test.

## Host evidence

See `build/codex/e500boot-report.md` for the commands and numbers.
