# PC Card (PCMCIA) and CardBus: the Linux v6.12 socket and Card Services port

## upd13d Round 1: integration and Italian PC Card terminology (2026-12-03)

The integrated module suite also exposed a stale priority ABI test: it
required the syscall enum to end immediately after call 106, so adding
the contracted PC Card call 107 failed despite all 5,318 target/native
layout checks passing. [WG14 N1570, section 6.7.2.2](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf#page=136)
specifies explicit enumerator values independently of later enumerators.
The same end-of-enum assumption existed in the power-call wiring test.
Decision: pin each test’s existing bindings exactly once within the syscall
enum, without coupling them to comments or the end of the enum. The ABI
layout oracle continues to pin call 107 and every PC Card record/constant.
No ABI header, syscall value or runtime behaviour changes.

The display-name audit also pinned the exact non-display resource-owner
filter in `core/devices.c`. Adding the already-represented `pccard-` owners
made that line stale; its audio owner `trident` was then misidentified as
a generic display-family reference. Refresh only that exact allowed line
and its non-display rationale. Keep the display-family detector and its
negative examples unchanged; do not exempt a file or a family globally.

The G30B boot-settings fixture also allowed only the pre-CardBus machine
files, so the new `pccard.cfg` read hit its `hwprofiles.cfg` assertion.
The owner's Resource Kit `wrkc24_4.htm`, "To change the memory window for
a PC Card device", describes Automatic Selection and an explicit manual
Start address. The integrated `system_settings.h` contract selects automatic
settings when the file is absent. Extend only the fixture's exact file
allowlist, count the new read and its folder-marker probe, and assert the
automatic defaults. Keep unknown filenames rejected and the production
boot-settings loader unchanged.

Checked the owner's read-only Italian Windows 98 SE media: `WIN98_25.CAB`
(`main.cpl`), `WIN98_44.CAB` (`systray.exe`), `WIN98_36.CAB`
(`mspcic.dll`, ANSI resources), and `inf/pcmcia.inf`. The applet is
`PC Card (PCMCIA)`; its tray status is `Stato PC Card (PCMCIA)`.
The tray uses `Interrompi`, while the properties dialog uses `Disattiva`
and describes stopped cards as disabled. The device class is `Slot PCMCIA`,
and the driver description is `Servizi schede PCMCIA`. The properties tab
is `Stato socket`; retaining that label is intentional.

Decision: keep the applet and card names in English as the Italian media
does; use the Italian verbs in their respective UI contexts, `Slot PCMCIA`
for the device class and slots in prose, and `Servizi schede PCMCIA` in
the shared-memory description. Give the tray tooltip a translation context
so its Italian status title can differ from the applet name. CiukiOS
explanatory sentences remain our own; no resource or binary is vendored.
[GNU gettext, section 3.4](https://www.gnu.org/software/gettext/manual/gettext.html)
describes contexts that distinguish translations of the same source string.
The stable `PC Card tray status` context separates the status tooltip from
the applet name without changing the English fallback.

The new PC Card tray snapshot file also predates the accepted upd13c
window chrome. Comparing the lane commit `788b470de` with the integrated
source shows the already-approved arcade captions and hard step shadows
in `theme.c`; the Italian Start label changed from `Avvio` to `Start`.
Reviewed every changed PC Card frame and reconciled those existing visual
choices with the terminology corrections. No theme or identity asset is
changed by this round. Other Control Panel pins are updated only for the
PCMCIA class rows and their effect on tree scrolling, or the PC Card applet.

The owner's Resource Kit `wrkc15_7.htm` (Plug and Play networking) and
`wrkc24_2.htm` (Using PC Cards) describe orderly removal from the taskbar
and notification on configuration; terminology changes preserve that
behaviour. Rechecked the primary upstream
[Card Services core](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c)
and [CardBus removal](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c):
upstream `socket_shutdown` blanks socket power before `cb_free` removes
CardBus PCI devices. CiukiOS already distinguishes orderly Stop (driver
teardown before the queued shutdown) from surprise removal (donor ordering),
as documented below. No lifecycle or resource policy change is required
by this integration round.


## Fifth-review correction (2026-12-03)

Rechecked the original [Linux v6.12 Card Services shutdown](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c),
[CardBus removal](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c)
and [yenta socket power control](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c).
In v6.12 the eject entry is `pccard_store_eject` in the pinned
[socket_sysfs.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/socket_sysfs.c),
not an exported `pcmcia_eject_card`. Its queued event reaches
`socket_remove`/`socket_shutdown`; the latter blanks
socket power before `cb_free` stops and removes the PCI devices. CiukiOS's
existing orderly Stop prepares storage and removes drivers first; surprise
removal retains the donor ordering. No donor change is needed for this fix.
The owner's read-only Windows 98 Resource Kit `wrkc15_7.htm` describes the
tray's orderly driver shutdown; `wrkc10_6.htm`, "Docking", distinguishes
software ejection after resolving open resources from unannounced manual
removal and its possible data loss. Neither source defines CiukiOS's FAT
recovery-object lifetime; the following is the local implementation decision.

Shared `remove_locked` must release the FAT session even on surprise loss,
including PC Card, USB unplug and removable-reader media change. Announce
cache media loss first so active operations fail without flushing the lost
medium; then acquire the exclusive volume reservation and run the existing
no-I/O `fat_commit_unmount` before clearing `mounted`. This unregisters the
fault marker and frees the owned compaction redo page once. Cleanup runs
outside the namespace lock while the reservation excludes active readers
and mutations. It does not prepare, clean, write, flush, allocate or refuse.
Repeating removal or a late orderly close sees an unmounted volume and
cannot release either object again. Fallible Stop preparation remains intact.

Host regressions observe the real marker API and page allocator with linker
wrappers. They require both releases exactly once, after `cache_media_lost`
and while still mounted, and check cleared recovery state, stale handles,
repeated detach and unchanged device write/flush counts. The PC Card case
uses upstream `ata_host_detach` through the platform and production storage;
the USB case uses actual detach/service and the BOT model with FAT16/FAT32.
A deterministic threaded race holds an orderly PC Card Stop in flush while
surprise removal publishes loss and waits for its reservation: the recovery
view survives until Stop returns EIO and drains, then is released once.

## Fourth-review correction (2026-12-03)

Rechecked [Linux v6.12 cs.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c),
[cardbus.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c)
and [yenta_socket.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c):
socket shutdown removes power before CardBus PCI removal, so CiukiOS still
prepares storage and removes drivers through its orderly Stop glue first.
The owner's read-only Windows 98 Resource Kit, `wrkc10_6.htm` (ejection),
requires resolving open resources before removal; `wrkc15_7.htm` describes
the tray's orderly driver shutdown. `wrkc10_1.htm` and `wrkc10_6.htm` ("How
Win.com Determines Improper Shutdown") describe the read/write error flag
that requests ScanDisk with a surface scan. These sources establish the
orderly-removal and persistent-error behaviour; the split below is the
CiukiOS implementation decision, not an upstream Linux API.

The fallible preparation path must retain the mounted session's cache fault
marker and compaction recovery overlay. Even after FAT preparation succeeds,
the parent-device flush or another ATA unit can refuse Stop. Unregistering
the marker at that point makes later write faults sticky; discarding the
overlay loses the retained mount's view. Move both operations to the void
`fat_commit_unmount`, called only after every preparation succeeds, by both
ordinary FAT unmount and VFS prepared detach. Run this cleanup outside the
VFS namespace lock while retaining the exclusive volume reservation, as
preparation already does. Commit adds no device I/O, allocation, refusal or
panic path. Donor sources and public ABI remain unchanged.

The production two-unit flush-refusal fixture now puts FAT16 first (FAT12
has no hard-error bit), verifies unchanged cache recovery state after the
second unit refuses, then injects a transient write error on the retained
mount. It checks durable hard-error flags in both FAT copies, deferred
retry without sticky EIO/read-only revocation, successful persistence on
retry and continued VFS mutations with the hard-error flag retained.
The FAT16 oracle uses `HrdErrBitMask = 0x4000` from Microsoft's
[FAT specification 1.03, page 18](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf#page=18)
(the original Microsoft paper, mirrored by PCjs): a cleared bit records
disk I/O errors; FAT12 has no corresponding flag.

## Third-review corrections (2026-12-03)

Rechecked [Linux v6.12 cs.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c),
[cardbus.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c),
[yenta_socket.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c),
and [PCI remove.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/remove.c).
The socket PM callback acquires `skt_mutex` through `__pcmcia_pm_op`;
`socket_complete_resume` removes the old PCI functions and scans fresh ones.
Surprise shutdown holds the same mutex across its sleep, power-down and
`cb_free`. Suppression before acquiring that mutex can hide a real removal.
The glue therefore selects the old functions inside the locked callback
and attach the reason to those PCI objects, which are destroyed by the
rebind. Newly scanned functions and concurrent shutdowns inherit no marker.
Donor `cs.c` and `cardbus.c` remain unchanged; `up_cs.c` invokes their static
PM helpers through a glue callback with the same locking and warning policy.

The owner's Resource Kit, `wrkc15_7.htm` (PC Card tray removal) and
`wrkc10_6.htm` (ejection and open resources), still requires orderly driver
shutdown and refusal before removal when files remain open. Native VFS
reservations must cover the union of every affected drive before any
per-device check: expanding a retained set behind a second drive's reader,
reservation or mutation violates `reserve_file_request`'s lock ordering.
All reference checks and durable preparation, including clean flags and
device flushes, finish for all units under that union before any mount
is withdrawn. A preparation error leaves every unit published and mounted;
the commit phase only withdraws prepared mounts and cannot refuse.
`fat_prepare_unmount` factors the existing FAT clean/flush work out of
`fat_unmount` without withdrawing the mount. `vfs_detach_prepared_locked`
retains the original identity/watch/namespace notifications but has no
reference check or FAT I/O; other filesystem destructors keep their void
cleanup semantics. Ordinary `vfs_detach_locked` still preflights and runs
the durable unmount before this publication step.

An upstream `ata_host_detach` is already irreversible. Detection status
cannot identify the old card after standby replacement. Published units
reaching this callback without successful Stop preparation must be expired
as lost media, their requests cancelled and IRQ membership detached; they
must never veto teardown or write cached old data to the replacement.
libata records successful Stop preparation on the old host instead of
guessing from `SS_DETECT`. The platform always uses ATA's cancel/drain
mode without commands: an orderly Stop has already flushed all units, and
unprepared removal must not access the replacement's registers. This mode
does not determine the tray's user-visible surprise-removal reason.

Targeted host regressions cover a second unit with a concurrent reservation
or mutation, a second-unit flush error, an old open writable handle through the actual
`ata_host_detach`/`port_end` caller with `SS_DETECT` still set, and complete
waiting behind pccardd's real surprise shutdown. A separate client-model
case executes actual standby CIS-mismatch replacement through ds.c,
pata_pcmcia and libata. The existing ordinary
resume and powered-at-driver-stop assertions remain required.

## Second-review corrections (2026-12-03)

Primary-source checks before implementation:

* [Linux v6.12 cs.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c):
  `socket_shutdown` calls the 16-bit removal callback, blanks the socket
  through yenta, then calls `cb_free`. `socket_complete_resume` deliberately
  frees and re-adds CardBus functions. That rebind is not an unsafe removal.
* [cardbus.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c):
  `cb_free` uses `pci_stop_and_remove_bus_device`, including children of a
  bridge on the card. Orderly CiukiOS Stop must call this path while power
  and windows remain present, before the queued upstream eject. Surprise
  removal retains the upstream shutdown order. No change to `cs.c`.
* [yenta_socket.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c):
  `yenta_set_socket` immediately powers off when Vcc is zero. Driver removal
  therefore cannot wait until the upstream shutdown's later `cb_free`.
* `socket_sysfs.c` in the verified v6.12 donor queues `PCMCIA_UEVENT_EJECT`;
  `pccardd` consumes it under `skt_mutex` and calls `socket_remove`.
  `pcmcia_eject_card` is an older API and is absent from v6.12. The pinned
  online socket_sysfs URL was attempted but unavailable; this detail was
  checked in the local hash-verified donor.
* [setup-bus.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/setup-bus.c):
  `pdev_sort_resources` panics on tracker allocation failure. The extracted
  port must return an assignment failure, free its temporary list, and
  leave that bridge's functions visible without activating drivers. Record
  the generated-source adaptation in `PATCHES.md`.
* [libata-core.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-core.c)
  and [PM main.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/base/power/main.c):
  device errors belong to the PM transaction. Preserve the first ATA resume
  error while attempting the remaining channels. Defer newly discovered
  16-bit NICs until the network core finishes its own resume.
* Owner's Windows 98 Resource Kit, read-only `build/rskt/wrkc24_2.htm`
  (PC Card drivers and dynamic removal), `wrkc15_7.htm` (PC Card tray action
  performs orderly network shutdown and unloads drivers), `wrkc10_6.htm`
  (ejection resolves open resources before removal). These support the
  lead's required driver-before-power order and refusal while files are
  open. Native `mount.c` already refuses open files/current directories;
  Stop must preflight storage before committing client teardown and return
  that refusal to the existing tray notification.

Implemented boundaries and regression coverage:

* `pccard_stop` holds `skt_mutex` through the libata/storage preflight and
  orderly `cb_free`, then queues the unchanged upstream eject. Storage
  reserves and checks all published ATA units before detaching any of them;
  an open file, current directory or active transaction refuses Stop while
  preserving publication and mounts. Third review supersedes the former
  teardown refusal with unconditional retirement of unprepared old media.
  The tray distinguishes busy from timeout in English and Italian.
  The new production-function fixture links the real FAT/storage/VFS stack
  and exercises an open writable file and cwd on the second unit.
* Generated resource sorting returns `-ENOMEM`, frees the temporary list
  and aborts assignment for that bridge. `PATCHES.md` lists every generated
  change; the obsolete fatal adapter was removed entirely. The model fails
  the first and second tracker, checks no driver notification/configuration,
  inventory-generation updates and successful subsequent insertion. New ABI
  flag `CIUKI_PCCARD_FN_RESOURCE_FAILED` exposes these discovered functions
  to Device Manager without native/NDIS activation; its value is in the ABI
  oracle. No record layout changes.
* libata resumes every channel and returns the first failure through
  `pccard_resume_early` to the existing standby transaction. The CF model
  injects `-EIO` at the ATA channel resume boundary, after socket/COR restore.
* A sleeping network core returns `-EAGAIN` before attachment. The client
  bridge retains that card and retries it when `net_power_resume` reopens
  admission; an early requery visits each pending item once. A pending card
  removed before resume cancels its retry. The full pcnet_cs model exercises
  discovery/requery/removal/replacement while asleep, then packet traffic
  after network resume, without an extra insertion event.
* Only functions selected by the locked `socket_complete_resume` rebind
  suppress the unsafe-removal counter. Ordinary CardBus resume preserves the counter;
  subsequent real removal increments it. Orderly Stop tests assert the
  socket is still powered at driver removal, including a bridge-on-card.

Host evidence, exact commands and required lead reruns are in
`build/codex/cardbus-report.md`. The previous cross-lane NDIS installed-package
consumer integration in section 12 and real-controller qualification remain
lead-owned; host models do not supply hardware evidence.

Directive `fx-cardbus` (2026-11-29). Rounds 1 and 2 (round 2: the lead's
decisions of 2026-11-29 04:03 and the remaining items). Driver method rules 2 and 3
(AGENTS.md "Driver method" on `main`): the upstream PC Card core is ported
whole and unchanged; CiukiOS writes only the platform glue and lists every
place where its glue behaves differently from Linux.

## 1. Sources

| Source | Version | Where | Used for |
| --- | --- | --- | --- |
| Linux `drivers/pcmcia/yenta_socket.c`, `yenta_socket.h`, `ti113x.h`, `ricoh.h`, `o2micro.h`, `topic.h`, `i82365.h` | v6.12 | `third_party/linux-pcmcia-6.12/drivers/pcmcia` | CardBus/ExCA socket driver and the four vendor families (TI and ENE, Ricoh, O2Micro, Toshiba ToPIC) |
| Linux `cs.c`, `cs_internal.h`, `cardbus.c`, `socket_sysfs.c` | v6.12 | same | Card Services core: `pccardd`, insertion/removal, power-up and reset sequencing, CardBus card add/remove, the socket's sysfs controls |
| Linux `rsrc_nonstatic.c`, `rsrc_mgr.c`, `pcmcia_resource.c` | v6.12 | same | the resource database (I/O and memory probing), window and I/O/IRQ assignment for 16-bit cards |
| Linux `cistpl.c`, `pcmcia_cis.c`, `ds.c` | v6.12 | same | CIS reading and parsing, the 16-bit device model and driver matching (`pcmcia_bus_type`), replacement CIS loading |
| Linux `include/pcmcia/*.h`, `include/uapi/linux/pci_regs.h`, `include/linux/pci_ids.h` | v6.12 | `third_party/linux-pcmcia-6.12/include` | unchanged headers |
| Linux `drivers/pci/setup-bus.c` | v6.12 | `third_party/linux-pcmcia-6.12/drivers/pci` | `pci_setup_cardbus` and `pci_bus_size_cardbus`, cut out verbatim at build time (`build.py`) |
| Linux `drivers/pci/probe.c`, `setup-res.c`, `bus.c`, `remove.c`, `pci.c`; `kernel/resource.c`; `arch/x86/pci/i386.c`; `arch/x86/kernel/e820.c`, `probe_roms.c`; `kernel/irq/autoprobe.c` | v6.12 | read from git.kernel.org (not vendored) | the PCI-core and resource-tree functions `pci_core.c` and `linux_core.c` follow, cited function by function |
| Linux `drivers/net/ethernet/8390/pcnet_cs.c`, `drivers/net/ethernet/3com/3c589_cs.c`, `drivers/tty/serial/8250/serial_cs.c`, `drivers/ata/pata_pcmcia.c` | v6.12 | `third_party/linux-pcmcia-6.12/drivers` | the 16-bit client drivers, built whole since round 2 (section 9) |
| Linux `drivers/net/ethernet/8390/lib8390.c`, `8390.h` | v6.12 | `third_party/linux-netport2-6.12/8390` (the netlinux donor) | pcnet_cs's 8390 core, built as `8390.c` builds it (section 9) |
| Linux `drivers/net/ethernet/8390/8390.c`, `drivers/ata/libata-core.c`, `libata-sff.c`, `include/linux/libata.h`, `include/linux/ata.h`, `lib/iomap.c`, `drivers/base/power/main.c`, `kernel/irq/pm.c`, `kernel/irq/chip.c` | v6.12 | read from git.kernel.org (not vendored) | the entry points `pcnet_cs.c` (netlinux), `libata.c`, the PM phases of `pccard.c` and the autoprobe states follow, cited function by function |
| CF+ and CompactFlash Specification | 3.0 | CompactFlash Association | the CIS of the CompactFlash card in the host tests (section 10) |
| linux-firmware `cis/*.cis`, `cis/src/*.cis`, `WHENCE` | main, fetched 2026-11-29 | `third_party/linux-pcmcia-6.12/firmware` | replacement CIS files (built into the kernel) and real CIS dumps for the tests; GPL-2.0-only OR MPL-1.1 (WHENCE) |
| pcmciautils | 018 (sha256 `57c27be8…558e6558`, kernel.org mirror) | `third_party/linux-pcmcia-6.12/pcmciautils` | `config/config.opts` (the resource ranges), `src/startup.c` (pcmcia-socket-startup), `udev/rules-*` |
| Microsoft Windows 98 Resource Kit | 1998 | `build/rskt` (owner's copy, read-only) | user-visible behaviour: wrkc24_1 ("PC Card Devices and CardBus"), wrkc24_2 ("PC Card class: PC Card sockets", "beeps when the device is configured and loaded", "Using PC Cards"), wrkc24_4 (controller properties, Global Settings, memory window), wrkc15_7 ("click the PC Card icon on the taskbar to remove the card … orderly shutdown of the affected network components"), wrkc30_2 |

Each vendored file is unchanged; `third_party/linux-pcmcia-6.12/UPSTREAM.json`
records its upstream path, tag, SHA-256 and Git blob, and `build.py` refuses
to build when one differs.

## 2. What existed before

`pci_scan` (`src/kernel/core/registry.c`) enumerated bus 0 and firmware-
configured PCI-PCI buses; fx-ndis round 17 (branch `wt/ndis` 66aa5640b,
not yet on this line) adds the CardBus bus of a bridge whose numbers the
firmware set, and `pci_irq_routed` for its functions through the bridge.
Nothing powered, reset or watched a socket, nothing assigned bus numbers or
windows for a bridge the firmware left unconfigured, and no 16-bit PC Card
could work.

## 3. Structure

```
 the unchanged units (up_*.c include them)       yenta_socket  cs  cardbus  socket_sysfs
                                                 rsrc_nonstatic rsrc_mgr pcmcia_resource
                                                 cistpl  pcmcia_cis  ds
                                                 round 2: up_serial_cs, up_pata_pcmcia
 the private Linux API                           pcmcia_linux.h, compat/{linux,asm}/*.h
                                                 linux_core.c (locks, threads, timers, resources,
                                                 driver core, sysfs, IRQ glue, firmware, crc32)
                                                 pci_core.c (the PCI core CardBus needs)
                                                 round 2: serial8250.c (8250 core -> COM driver),
                                                 libata.h/.c (libata subset -> ATA layer),
                                                 pccard_client.c/.h (the bridge for clients
                                                 built elsewhere)
 the CiukiOS PC Card service                     pccard.c (start, pcmcia-socket-startup, query, Stop,
                                                 events), pccard_drivers.c
 the platform boundary                           platform.h
   kernel                                        kernel_platform.c (CiukiOS services),
                                                 kernel_hooks.c (registry, inventory, standby),
                                                 kernel_syscall.c (call 107)
 elsewhere in the kernel (round 2)               arch/irq_autoprobe.c (autoprobe line states),
                                                 drivers/ata.c ata_hotplug_*, drivers/net.c
                                                 net_pccard_*, drivers/com.c com_pccard_*,
                                                 netlinux/pccard.c, pcnet_cs.c, 3c589_cs.c,
                                                 compat/pcmcia/*.h (the NIC units' side)
   host tests                                    tests/host/pcmcia/sim.c (models)
```

`pccard.c`, the compat layer and the units are the same objects in the kernel
and in the host tests; only `platform.h` has two implementations.

## 4. The private Linux API (`pcmcia_linux.h`, `linux_core.c`)

The configuration is that of an i386 laptop kernel: `CONFIG_PCCARD`,
`CONFIG_PCMCIA`, `CONFIG_CARDBUS`, `CONFIG_YENTA` with TI/ENE, Ricoh, O2Micro
and Toshiba, `CONFIG_PCMCIA_PROBE` (ISA), `CONFIG_PCMCIA_LOAD_CIS`,
`CONFIG_PCI`, `CONFIG_X86`, `CONFIG_PM`. Types are i386's (`resource_size_t`
and `phys_addr_t` 32 bits); the host tests are built with `-m32`.

| Linux | CiukiOS | Note |
| --- | --- | --- |
| `kthread_run`, `kthread_stop`, `kthread_should_stop`, `schedule`, `wake_up_process`, `set_current_state` | `task_create_kernel` + one `kwait` for the port | a wake while the thread runs is kept until it next sleeps (one CPU, no preemption: no lost event between `pccardd`'s last look at its events and `schedule()`) |
| `mutex`, `rw_semaphore`, `completion` | sleeping waits on the same `kwait` | `kwait_wake_all` in thread context, `kwait_wake_irq` with interrupts off |
| `spin_lock_irqsave` | `irq_save` | uniprocessor |
| `timer_list` | `ktimer` | `timer_shutdown_sync` = `ktimer_shutdown_sync` |
| `msleep`, `udelay`, `mdelay` | `task_sleep_ms`, `udelay` (1 ms steps) | |
| `kmalloc`, `kfree` | `kzalloc` below 2040 bytes, `kpages_alloc` above | always zeroed |
| `request_irq(IRQF_SHARED)`, `free_irq` | one registry IRQ claim (`pccard-<name>.<n>`) and one shared-chain member per call | the chain qualifies the line (`pci_irq_routed`); handlers run with interrupts off as in Linux |
| `probe_irq_on`, `probe_irq_mask` | kernel/irq/autoprobe.c step by step (`linux_core.c`) on the 8259A states of `arch/irq_autoprobe.c` | round 2, lead decision 1: the lines without an action (no handler, no registry claim, not the cascade) are started, the 20 ms and 100 ms waits, lines that fired early are spurious and shut down, an interrupt on a started line without handler clears IRQS_WAITING and masks the line (chip.c `handle_edge_irq`/`handle_level_irq` with no action: `mask_ack_irq`, trap.c `irq_probe_fired`). yenta's `yenta_probe_irq` (`isa_probe=1`, `isa_interrupts` 0x0ef8) then finds the lines the controller really drives, and `pcmcia_setup_irq` picks an exclusive ISA line, else a shared one, else the PCI line, as upstream. An ISA line is held with one exclusive registry claim (`pccard-isaN`) and the port's handler for as long as it has members (Linux `__setup_irq`: shared only when every request is IRQF_SHARED) |
| `struct resource` tree (`request_resource`, `release_resource`, `allocate_resource`, `__request_region`, `adjust_resource`) | kernel/resource.c's rules over the port's own tree | below the I/O or memory root, or below a PCI-PCI bridge window, a range must also be free in the system (`pcp_space_busy`, x86's `arch_remove_reservations` role); the port's ranges there become registry claims (`pccard-…`) |
| driver core (`device_add`, `driver_register`, bus `match`/`probe`/`remove`, `class_interface`, `get/put_device`) | `linux_core.c` | drivers/base rules for the cases the units use |
| sysfs attributes | kept per device; the glue calls `show`/`store` by name | how Linux's user space drives the core (section 6) |
| `request_firmware` | the linux-firmware `cis/*.cis` files, generated into the kernel by `build.py` | |
| `dev_dbg`, `pr_debug` | off unless `pcl_debug` | dynamic debug |

`dev_name` returns NULL before `dev_set_name` as Linux's does, so `ds.c`'s
device name is upstream's (`pcmcia(null)`).

## 5. The PCI core CardBus needs (`pci_core.c`)

Only CardBus bridges, the PCI-PCI bridges above them and the functions of a
CardBus card get `pci_dev` objects; every other function remains the
registry's.

* **Bus numbers** (probe.c `pci_scan_bridge_extend`): as on Linux, CardBus
  bridges are always numbered by the scan, whatever the firmware set — pass 0
  turns forwarding off, pass 1 gives the bridge the highest bus seen plus
  one, `CARDBUS_RESERVE_BUSNR` (3) more for cards with a bridge, and the
  secondary latency timer 176. The functions the boot inventory had on the
  old CardBus bus (fx-ndis round 17) are dropped from the registry first
  (`pcp_pci_bus_retired`). A PCI-PCI bridge the firmware left unconfigured is
  left alone (the registry does not descend it either).
* **Windows** (setup-bus.c, x86 boot order): BAR 0 is claimed, then the
  unchanged `pci_bus_size_cardbus` (two 256-byte I/O windows, 64 MiB of
  prefetchable and 64 MiB of memory) and assignment from the bridge's bus
  (setup-res.c `__pci_assign_resource`, bus.c `pci_bus_alloc_resource`,
  i386.c `pcibios_align_resource`, `PCIBIOS_MIN_IO` 0x1000 and
  `PCIBIOS_MIN_MEM` = e820.c's PCI gap), then the unchanged
  `pci_setup_cardbus`. yenta then finds them allocated; when they could not
  be, yenta's own adaptive `yenta_allocate_resources` runs, as on Linux.
  `realloc_head` is NULL (the sizes are required, not optional): the result
  is the same when the space exists, and yenta's fallback covers the rest.
* **Card functions** (cardbus.c `cb_alloc`): `pci_scan_slot` (probe.c
  `pci_scan_single_device`/`pci_setup_device`/`__pci_read_base` with decode
  off around sizing), `pci_bus_assign_resources` (largest alignment first),
  `pci_bus_add_devices` → the registry inventory (section 7).
* **A PCI-PCI bridge on a card** (round 2; docking cards): `pci_scan_bridge`
  numbers it inside the range the CardBus bridge reserved (probe.c,
  `available_buses` 0), `pci_read_bridge_windows`/`pci_read_bridge_bases`
  read its window capabilities, its child bus is scanned, and cardbus.c's
  `pci_bus_size_bridges`/`pci_bus_assign_resources` run as the unchanged
  setup-bus.c text (`pbus_size_io`, `pbus_size_mem`,
  `pbus_assign_resources_sorted`, `pci_setup_bridge`, cut out by `build.py`
  with their helpers); functions behind it reach the inventory after the
  card's own, and leave before them (remove.c `pci_stop_bus_device`, children
  in reverse order). `pci_enable_device` counts enables (`enable_cnt`) and
  `pci_restore_state` restores only differing dwords as pci.c does.
* `pci_fixup_cardbus` is pci.c's empty `__weak` default, as on x86.

## 6. Start and user space (`pccard.c`)

`pccard_start` (init, before the network layer; not in safe mode) runs
Linux's order: `cs.c` (`subsys_initcall`), `rsrc_nonstatic.c`
(`module_init`), `ds.c` (`fs_initcall`), the PCI scan and CardBus windows,
then `yenta_socket` (`module_pci_driver`). CiukiOS then does what Linux's
user space does with udev and pcmciautils 018:

* **pcmcia-socket-startup** (`udev/rules-nonstaticsocket`, `src/startup.c`)
  for every socket: each `include` range of `config/config.opts` is written
  to `available_resources_io`/`available_resources_mem` as
  `"0x%08lx - 0x%08lx"`, then `available_resources_setup_done` = `"42"`.
  rsrc_nonstatic then probes the I/O ranges (`do_io_probe`, x86 with
  `CONFIG_PCMCIA_PROBE`) and memory ranges as on Linux; every probe first
  takes the range in the tree, so nothing the system holds is touched.
  (rsrc_nonstatic adds a bridge's own parent windows only when the bridge is
  not on bus 0; on bus 0 these ranges are the database, as on Linux.)
* **`ATTR{allow_func_id_match}="1"`** (`udev/rules-base`: "the weak matching
  by func_id is only allowed _after_ modprobe returns"): written as each
  16-bit device is added. CiukiOS's drivers are built in and were already
  offered the device by `device_add`; the write requeries the socket.
* `pcmcia-check-broken-cis` is not run: the drivers' `PCMCIA_DEV_ID_MATCH_
  FAKE_CIS` entries load replacement CIS files through `request_firmware`.

## 7. The device registry, Device Manager, the network layer and NDIS

* `registry_pci_add` / `registry_pci_remove` / `registry_pci_remove_bus`
  (`registry.c`): a CardBus function enters the inventory after its BARs and
  line (the bridge's, `cardbus_config_irq_and_cls`) are assigned, with its
  BAR sizes and flags for `pci_bar_bytes`/`pci_bar_flags`, and leaves after
  its driver was told to stop. A removed entry that is not the last becomes
  a tombstone (vendor 0xffff) so indexes other owners hold (the NDIS host
  binds by index) never point at another function; the next card reuses it.
  Each change moves the inventory generation.
* Subscribers (`registry_pci_hotplug_register`) hear an addition after the
  entry exists and a removal before it goes. `net.c` attaches a native
  driver to an added NIC as `net_init` does at boot and stops the interface
  of a leaving one; `ndis/native.c` stops a live NDIS host whose adapter is
  leaving ("device-removed"), the orderly shutdown of RK wrkc15_7.
* `pci_irq_routed` qualifies a CardBus function through its bridge (fx-ndis
  round 17's change, applied here byte-identically so both merge).
* **The NDIS host on a hot insert** (round 2): a network-class function that
  arrives calls `ndis_installed_schedule` (wt/ndis `installed.c`, weak here
  until that line is merged): the kmod worker runs the boot scan again, which
  starts the installed package of a new BDF (Windows 98 loads the card's
  driver when the card is configured, RK wrkc24_2). The native drivers have
  the first look (net.c subscribes first). A removal stops the live host and
  calls `ndis_installed_removed` (weak; section 12: wt/ndis must retire the
  stopped instance so a re-inserted card at the same BDF starts again).
* Device Manager (`devices.c`): CardBus/PC Card controllers are in the new
  class "PCMCIA socket" (`CIUKI_DEVICE_PCMCIA`, Windows 98's class) bound to
  `yenta_socket` with the socket's state; each 16-bit card function is a row
  of bus type `CIUKI_BUS_PCMCIA` (bus = socket, function = CIS function) in
  the class of its CISTPL_FUNCID (network, port, disk, display, system), with
  its I/O, memory and IRQ; CardBus functions are PCI rows. The port's own
  registry leases are named `pccard-…` and are not shown as legacy devices.
* The space check the port asks of the system (`pcp_space_busy`): the e820
  map, the kernel image, 0x0-0xfff, the legacy video window 0xa0000-0xbffff,
  option ROMs found by signature in 0xc0000-0xdffff (probe_roms.c), the
  system ROM 0xf0000-0xfffff, 0xfec00000-4 GiB; I/O below 0x100 and
  0xcf8-0xcff; every inventoried function's BARs and ROM except the CardBus
  bridges the port drives and their card buses; and every registry claim.

## 8. User-visible behaviour

* **Call 107 `CIUKI_SYS_PCCARD`** (`struct ciuki_pccard_control`): QUERY
  returns every socket (controller, family, line, Vcc/Vpp, CardBus bus,
  flags PRESENT/CARDBUS/POWERED/STOPPED/SUSPENDED/POLLED/SURPRISE/
  UNSUPPORTED, insertions) and up to four functions (CIS identity or PCI
  IDs, product string, driver, I/O, memory, IRQ); STOP is Windows 98's
  "Stop" (Linux `pccardctl eject`: the socket's `card_eject`), allowed to the
  interactive session or SYSTEM as USB safe removal is, and returns once the
  card is stopped. A stopped card is reported until it leaves the socket; a
  card removed without Stop sets SURPRISE (Windows 98's "Display warning if
  card is removed before it is stopped").
* **The PC Card (PCMCIA) applet** (Control Panel, Hardware and Sound;
  `apps/control/pccard.inc`, `control.exe --panel=pccard`): Socket Status as
  Windows 98 lists it, one entry per socket (the card's product string, or
  "(Empty)", or "(Stopped: you may remove the card)") with its state
  (Working, Driver loaded, No driver, Stopped); Stop (call 107) with
  Windows 98's "You may safely remove this device."; the list follows the
  kernel's generation once a second while the page is open; a card removed
  without Stop is reported. Italian and English. Area self-test check
  `cp.pccard`, feature inventory row CP-23 (partial).
* **Device Manager**: the "PCMCIA socket" class (Italian "Socket PCMCIA") and
  its Add New Hardware entry; 16-bit card rows on the "PC Card" bus.
* **Round 2, the taskbar control** (`apps/desktop/shell_pccard.inc`,
  `pccard.c`): the PC Card icon stands in the notification area while a card
  is in a socket and "Show control on taskbar" is set; a left click lists one
  "Stop <card>" per card, a right click "Adjust PC Card Properties", a double
  click opens the applet; Stop runs call 107 off the UI thread and ends with
  "You may safely remove this device." (or the refusal). A card configured
  by its driver beeps low then high, a card stopped or removed high then low
  (RK wrkc24_2 "beeps when the device is configured and loaded"; "Disable PC
  card sound effects"); a card pulled out before Stop brings the warning
  ("Display warning if card is removed before it is stopped"; the kernel
  counts such removals per socket, `surprises`). The sockets come from call
  107 read once a second while the machine has sockets (the generation tells
  what moved).
* **Round 2, the applet's two tabs** (Windows 98's PC Card (PCMCIA)
  Properties): Socket Status with the two check boxes, Global Settings with
  "Card services shared memory" (RK wrkc24_4, "To change the memory window
  for a PC Card device": Automatic selection off, a Start address, the End
  and Length, applied at the next restart) and "Disable PC card sound
  effects". The three check boxes are the user's (`desktop.cfg`:
  `pccard_tray`, `pccard_warning`, `pccard_sounds`, `pccard_prefs.h`); the
  memory window is the machine's: SYSTEM SETTING 13 (`CIUKI_SYSTEM_SETTING_
  PCCARD`) writes `pccard.cfg` (`memory=auto|0xSTART-0xEND`, 4 KiB aligned,
  at least 4 KiB, at or above 0xc0000; administrators), read at boot and
  applied by pcmcia-socket-startup: with Automatic selection off the window
  is the only memory range written to the sockets. Call 107 reports it
  (`CIUKI_PCCARD_INFO_MEMORY_MANUAL`, `memory_start`/`memory_end`; in
  automatic mode the window the sockets read the CIS through).

## 9. 16-bit card drivers (round 2)

`pccard_drivers.c` registers, in drivers/Makefile's order, the four Linux
v6.12 client drivers, each compiled whole and unchanged:

* **serial_cs** (`up_serial_cs.c` in the port's API). Its 8250 core
  (`serial8250_register_8250_port`, `_unregister_port`, `_suspend_port`,
  `_resume_port`) is `serial8250.c`: the UART goes to CiukiOS's COM driver
  (`com_pccard_add`, origin `CIUKI_COM_PCCARD`), which borrows the registry
  claim of the card's I/O window the port holds and takes the card's line
  (an ISA line from the autoprobe or the socket's PCI line); COM numbering,
  the UART's probe and its Device Manager row ("PC Card" bus) are the COM
  driver's. **Differs:** Linux's 8250 autoconfig is replaced by the COM
  driver's own classification of the UART.
* **pata_pcmcia** (`up_pata_pcmcia.c` with `libata.h`/`libata.c`, the
  libata subset it calls). `pcmcia_check_one_config`, the iomaps, nIEN and
  the KME quirk are the driver's; `ata_host_activate` hands each port's
  command block and control register and the card's line to CiukiOS's ATA
  layer (`platform.h pcp_ata_*`, `drivers/ata.c ata_hotplug_*`): a channel
  slot the boot scan left without hardware (or one whose card left), PIO on
  the port's I/O accessors, discovery as at boot (SRST, signatures,
  IDENTIFY), then **the driver's own `set_mode`** on the units' IDENTIFY
  words (pata_pcmcia drops a ghost slave of an adapter without slave decode:
  same firmware, model and serial), then the kept units' request queue and
  their removable drives in the storage layer (`storage_add_removable`, as
  USB mass storage). An 8-bit card (`pcmcia_8bit_port_ops`) moves each data
  word as two byte cycles. `ata_host_detach` flushes the write cache on Stop
  and issues nothing after a removal (the card's socket detect decides). The
  ATA ports suspend before their 16-bit function and resume after it
  (Linux's dpm order: FLUSH CACHE and STANDBY IMMEDIATE, then IDLE IMMEDIATE
  and the modes after the card is configured again); the ATA stage of
  standby skips these channels. **Differs:** libata's EH, transfer-mode
  selection and SCSI translation are the ATA layer's own (PIO 0 timing is the
  socket's I/O cycle anyway); packet (ATAPI) units on a PC Card are
  identified but not published as drives.
* **pcnet_cs and 3c589_cs** run in the network layer's Linux environment
  (`src/kernel/drivers/netlinux`), where net_device, sk_buff, timers and
  lib8390 live, over the port's **client bridge**: `pccard_client.c` (port
  side) registers a `struct pcmcia_driver` with ds.c for each, whose id
  table is the driver's own (the layout is checked on both sides), and
  carries the driver-visible fields of `struct pcmcia_device` (resources,
  config_flags/index/regs/base, io_lines, vpp, irq, ids, prod_ids) to and
  from the bound device around each call: `pcmcia_loop_config` (the
  driver's callback sees every entry), `pcmcia_request_io`,
  `pcmcia_enable_device`, `pcmcia_disable_device`, `pcmcia_request_window`,
  `pcmcia_map_mem_page`, `pcmcia_release_window`, `pcmcia_get_tuple`,
  `pcmcia_dev_present` run unchanged on it; `netlinux/pccard.c` is the
  other side (`compat/pcmcia/ds.h`: the upstream record with the fields
  these drivers use, upstream constants, `device_id.h`, `cistpl.h`,
  `ciscode.h`, `cisreg.h` unchanged). pcnet_cs's 8390 core is lib8390.c with
  8390.c's exported entry points (`netlinux/pcnet_cs.c`). Each card becomes
  a network interface (`net.h net_pccard_add`, `netif_attach_pccard`): its
  init runs the driver's probe, its start the driver's ndo_open, its
  interrupt is a member of the card's line through the port
  (`pcp_irq_attach`), its I/O and clock the port's accessors; the I/O window
  is the port's, the interface holds only its DMA arena. A card bound
  before the network layer starts waits (Linux: the module loads after the
  core) and attaches from `net_init`. ds.c's remove stops the interface
  (the driver's remove inside the stop: unregister_netdev, release) and
  leaves its slot vacant for the next card; standby masks the interface and
  runs the driver's own suspend/resume in the PC Card stage. A removed card
  reads all ones: the units' guard, quiesce, idle and interrupt checks ask
  the socket's card-detect (`pcc_card_detect`) and treat it as the card's
  absence (no fault, no quarantine), and the driver's handler is gated
  while the card is gone. A probe the driver refuses (no station address)
  leaves the slot vacant. **Differs:** the worker owns the physical
  interrupt mask as for every netlinux unit (the drivers' IMR / SetIntrEnb
  writes are recorded and applied after the bounded pass); 3c589's
  AdapterFailure stays the driver's to handle (no quarantine).

## 10. Host tests

* `tests/host/pcmcia/run.sh` builds the units, the compat layer and
  `pccard.c` for i386 with ASan/UBSan (the upstream units with Linux's
  `-fno-strict-overflow` semantics) and runs `pcmcia_test` on
  `tests/host/pcmcia/sim.c`: a virtual microsecond clock, cooperative
  threads, interrupt delivery at every scheduling point, and register-level
  models of a **TI PCI1450** (device control "all serial" on a board without
  serialized IRQs, GPIO3 not INTA: yenta's `ti12xx_irqroute_func0` must find
  and fix the route) and a **Ricoh RL5C476 II** (firmware-configured), with
  the CardBus socket registers, ExCA registers, voltage sense, power good,
  reset lines and BAR sizing of a CardBus card. Checked: bus numbers and
  windows of the unconfigured bridge; the pcmciautils resource database
  (system ports probed out); card detect, interrogation, Vcc from the key
  and never above it (a 3.3 V card never gets 5 V); reset pulse ≥ 10 µs
  after ≥ 400 ms of Vcc (cs.c `reset_time`, `vcc_settle`), no configuration
  cycle before `unreset_delay`; the 13 linux-firmware CIS dumps with a
  source text parsed by cistpl.c/ds.c into exactly what `dump_cis` printed
  (VERS_1 strings, MANFID, FUNCID, CONFIG base, MFC functions) and the 3
  without one; the driver's I/O, COR index and the IRQ through the shared
  chain, its interrupt handled; removal while in use (driver removed,
  claims back, power off, SURPRISE); a replacement CIS through
  `request_firmware`; Stop of a 16-bit and of a CardBus card; a CardBus NIC
  behind the unconfigured bridge (BARs inside its windows, the bridge's
  line, the hotplug record, the CiukiOS driver told to stop on Stop and on
  surprise removal).
  The default is the required i386 runtime gate. `--native-model` is an
  explicit supplemental execution mode for a sandbox that prohibits i386
  syscalls; it does not supply target runtime evidence. Sanitizer options
  come from the caller. `test_kernel_ata.py` also checks the production
  platform add/remove bodies at the allocation and queue-lifetime boundaries.
* `tests/host/registry_hotplug_test.c`: the production registry's hot-plug
  inventory (subscribers' order, tombstones, reuse, bus renumbering,
  duplicates, a full inventory).
* `tests/host/pci_irq_test.c`: a CardBus function routed through its bridge
  (round 17's test, identical).
* `tests/host/desktop/device_manager_test.c` (`tests/host/test_devices.py`):
  the PC Card applet on real data (a 3Com Megahertz 3CXEM556 from its CIS and
  a CardBus RTL8139 with its driver), one row per socket, Stop sending call
  107 for the selected socket and the stopped state; pinned frames
  `control-pccard`, `control-pccard-stopped`; the "PCMCIA socket" class in
  the Device Manager tree and the Add New Hardware list.
* **Round 2** (all in `scripts/test/host_kernel_tests.sh` or the suites it
  runs):
  * `pcmcia_test` (sim models extended: the 8259A ISA lines, IRQSER/parallel
    wiring per controller, held and chattering lines, S3 power loss of the
    controllers and cards, a docking card with a PCI-PCI bridge): the ISA
    autoprobe (spurious, held and unwired lines left out), an exclusive ISA
    line, the next line, the PCI fallback, an MFC card's shared line; the
    bridge on a card (bus numbers, windows, BARs, line, removal order);
    standby through Linux's PM phases (headers restored, 16-bit card
    resumed, CardBus card removed and added again); Global Settings' window.
  * `drivers_test`: serial_cs on four linux-firmware CIS dumps (UARTs
    inside their windows with the window's lease, ISA and PCI lines,
    removal, Stop, standby); the client bridge with a plain-C client matched
    by **pcnet_cs's own KTI PE520 entry and its replacement CIS** (fields,
    loop_config/request_io/enable_device, the card's registers, attribute
    window, MANFID tuple, interrupt on the Ricoh's ISA line and the TI's PCI
    line, suspend/resume, Stop with ds.c's "not present" view and the card
    still detected, surprise removal); **pata_pcmcia** on a CompactFlash
    CIS (CF+ 3.0: FUNCID fixed disk, the contiguous 16-port entry and the
    primary entry): bound by its FUNC_ID entry, command block at the window
    and control at +0x0e, nIEN first, ghost slave dropped by the driver's
    set_mode, two real units kept, Stop (cache flushed) and removal
    (surprise), standby with the ATA port suspended while the card is
    powered and resumed after its COR is written again.
  * `tests/host/net/netlinux_run.py` (framework test, the production net.c
    and the NE2000/EL3 register models): pcnet_cs and 3c589_cs through the
    bridge's model — upstream id tables, a card bound before the network
    layer, configuration, the PreMax PE-200 station address from attribute
    memory (pcnet_cs hw_info) and the 3c589 EEPROM, frames both ways through
    the port's interrupt member, standby with the drivers' own
    suspend/resume, Stop, vacant-slot reuse, surprise removal without
    quarantine, a refused card leaving nothing behind; the units also pass
    the netlinux symbol checks (i686 production flags, `nlc_` names).
  * `ata_test pccard`: the ATA layer's hot-plug channel on the fake device
    (card ports, discovery, ghost slave never published, data, standby
    commands, Stop with FLUSH CACHE, surprise removal with no command, slot
    rules).
  * `irq_autoprobe_test`, `power_pccard_test` (the standby transaction's
    PC Card stage and its order), `pcmcia/syscall_test` (call 107's
    caller rules), `com_test` (PC Card UARTs), `ndis/native_test` (the
    hot-insert scan and retirement hooks), `test_pccard.py` (the taskbar
    control and the applet's tabs, both themes, Italian and English, pinned
    frames in `pccard-goldens.json`).

## 11. Checks the lead must run

QEMU has no CardBus or PC Card controller (no yenta-compatible device model),
so on QEMU only the absence is checked: the boot reaches the desktop with
`[pccard]` silent (no bridge, `pccard_start` returns 0), Device Manager and
call 107 report no socket, nothing else changes (network, USB, sound).

On hardware (the T23 and the other 1998–2004 laptops):

1. Boot log: `[pccard] … CardBus bridge found [ssss:dddd]`, the bus numbers
   (`CardBus bridge to [bus 0x-0y]`), the four windows, `ISA IRQ mask 0x0000,
   PCI irq N`, `Socket status: …`; for TI bridges the interrupt-route lines.
   An absent PCI line shows `no PCI IRQ, CardBus support disabled` (polled).
2. pcmcia-socket-startup: the `cs: IO port probe` / `memory probe` lines and
   their exclusions.
3. A 16-bit card (modem, NE2000 or 3Com NIC, CF adapter): insertion line
   `pccard: PCMCIA card inserted into slot N`, the ISA autoprobe result
   (`ISA IRQ mask 0x….`; the card's line: an ISA line or the socket's PCI
   line), Device Manager row with the card's product string and its driver
   (serial_cs, pcnet_cs, 3c589_cs, pata_pcmcia) working; the taskbar icon,
   the beeps, Stop from the icon and from the applet, removal with and
   without Stop (the warning).
   * NE2000-class / 3c589: `[net] pccard add driver=pcnet_cs irq=N
     result=0`, the interface's address, DHCP/ping; Stop gives `[net]
     pccard remove`; re-insertion into the vacant slot; a pull without Stop
     leaves no quarantined interface.
   * Modem / serial card: `0x…. (irq = N, …) is COMn`, a terminal on COMn.
   * CompactFlash in a PC Card adapter: `[ata…] pccard cmd=… ctl=… irq=…`,
     `pccard identified=1`, a removable drive letter, read/write, Stop (safe
     removal) and a pull.
4. A CardBus card: the function in Device Manager as a PCI row with BARs in
   the windows and the bridge's IRQ; a CardBus NIC handled by a native driver
   or the NDIS host (started by the hot-insert scan when its package is
   installed); Stop and surprise removal stop the driver first. A docking
   card with a bridge: its bus range and the functions behind it.
5. Standby with a card inserted (16-bit NIC, CF card, CardBus NIC):
   `pccard: N socket(s) suspended`, the resume lines, the NIC and drive
   working after resume; a card changed while asleep is removed and added
   again.
6. Global Settings: Automatic selection off with a window, restart, the
   `[settings] pccard memory=…` and `pcmcia-socket-startup: memory window …`
   lines, the CIS read through that window.

## 12. Remaining after round 2

* NDIS: after a CardBus NIC with an installed package leaves, wt/ndis keeps
  its stopped instance for that BDF (and its service loop records the host's
  stop as a fault attempt), so the same card re-inserted is not started
  again until the instance is retired. This lane calls the weak
  `ndis_installed_removed(p)`; its implementation belongs to wt/ndis
  `installed.c` (instance lifetime against its unlocked service loop, the
  attempt record): merge item for the lead.
* PC Card ATA packet units (a CD-ROM on a PC Card ATA interface) are
  identified but not bound to the optical layer.
* The CIS bin attribute and the other sysfs writes are not exposed to users.

## 13. Standby (round 2)

`core/power_quiesce.c` runs the PC Card stage after USB and before the
disks on the way down, its early resume right after the disks and its
completion after the network on the way back (`kernel_hooks.c
pccard_power_*`). `pccard.c` follows Linux's PM core over the port's
devices in `dpm_list` order (`drivers/base/power/main.c`): the ATA ports
below the cards first, then each 16-bit function's `pcmcia_dev_suspend`
(the driver's suspend, then its configuration released), the CardBus
functions' headers saved (`pci_pm_suspend_noirq`), the port's interrupt
handlers off (`kernel/irq/pm.c`), each socket's `socket_suspend` and the
yenta bridge's `suspend_noirq`; back: the bridge's header and
`resume_noirq`, `socket_early_resume`, the CardBus headers restored, the
handlers on, `socket_late_resume`, each 16-bit function's
`pcmcia_dev_resume` (configuration requested again, the driver's resume),
the ATA ports; `socket_complete_resume` (a CardBus card is removed and
added again: "We can't be sure the CardBus card is the same") runs after
the network layer resumed so the hot-plug events reach it.
`arch/sleep.c` leaves the card buses to the port. The network layer masks a
PC Card interface and leaves its resume to the card's own driver.

## 14. Continuation audit

Primary sources checked again against the saved round-2 implementation:
[Linux v6.12 Card Services](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c),
[yenta_socket](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c),
[CardBus enumeration](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cardbus.c),
[PCI probing](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/probe.c),
[bridge resource assignment](https://github.com/torvalds/linux/blob/v6.12/drivers/pci/setup-bus.c),
[PCI removal](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/remove.c),
[PM device ordering](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/base/power/main.c),
[ISA autoprobe](https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/irq/autoprobe.c),
and [libata lifetime](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-core.c).
The owner's Resource Kit text (`wrkc24_2.htm`, `wrkc24_4.htm`,
`wrkc15_7.htm`) confirms automatic driver configuration, the configured-card
beep, the memory-window setting taking effect after restart, and orderly
network shutdown on Stop. The existing upstream driver wrappers, PM phase
order and UI follow these sources; donor bytes remain unchanged.

Two lifetime corrections follow from the audit. Closing a UART whose card
has already left must free its software queues without accessing its old
I/O range, which may now belong to another card. An ATA channel whose queue
cannot drain within the removal deadline retains its platform context with
its channel slot; the IRQ member is detached, but the context must not be
freed while a request can still reference it. Allocate that context before
reserving the slot so allocation failure cannot consume a channel.
The upstream `pcmcia_dev_resume` returns its client's error to the PM core;
the native PM adapter must propagate that error to the standby transaction
as well, while still resuming the other functions. A resume callback failure
must not be reported as a successful system resume.

## NDIS merge: retained insertion and tuple cursors

The merged NDIS continuation extends `pccard_client` with insertion
references and stateful CIS cursors. The Linux device and bridge storage
survive until the last reference is released, while removal invalidates
ownership before calling the client. A retained old insertion cannot become
the replacement card. Cursor iteration uses unchanged cistpl.c, including
repeated tuples; no tuple state or kernel address is supplied by the guest.
The [NDIS part-11 record](ndis-fullmac-host.md#part-11-merged-socket-bridge-and-insertion-references)
distinguishes these primitives from the remaining Win9x packet/event engine
and the installed-host retirement/Stop integration. The native donor CIS
case stays intact; an authored two-entry CIS tests repeated tuples and old
references held across surprise loss, Stop and a new insertion.
