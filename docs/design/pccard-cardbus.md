# PC Card (PCMCIA) and CardBus: the Linux v6.12 socket and Card Services port

Directive `fx-cardbus` (2026-11-29). Round 1. Driver method rules 2 and 3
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
| Linux `drivers/net/ethernet/8390/pcnet_cs.c`, `drivers/net/ethernet/3com/3c589_cs.c`, `drivers/tty/serial/8250/serial_cs.c`, `drivers/ata/pata_pcmcia.c` | v6.12 | `third_party/linux-pcmcia-6.12/drivers` | the 16-bit client drivers (vendored for round 2, section 9) |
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
 the private Linux API                           pcmcia_linux.h, compat/{linux,asm}/*.h
                                                 linux_core.c (locks, threads, timers, resources,
                                                 driver core, sysfs, IRQ glue, firmware, crc32)
                                                 pci_core.c (the PCI core CardBus needs)
 the CiukiOS PC Card service                     pccard.c (start, pcmcia-socket-startup, query, Stop,
                                                 events), pccard_drivers.c
 the platform boundary                           platform.h
   kernel                                        kernel_platform.c (CiukiOS services),
                                                 kernel_hooks.c (registry, inventory, call 107)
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
| `probe_irq_on`, `probe_irq_mask` | return 0 | **differs:** CiukiOS does not start unclaimed ISA lines to watch them. yenta then finds `irq_mask` 0 (as with its `isa_probe=0`), and `pcmcia_setup_irq` gives every 16-bit card the socket's PCI interrupt ("but use the PCI irq otherwise"), on the shared chain, as the directive asks |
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
  **Differs:** a PCI-PCI bridge on a CardBus card (docking cards) is not
  configured (`pci_scan_bridge` logs it).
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
* **Round 2:** the PC Card taskbar icon with its Stop menu ("Show control on
  taskbar"), the insertion/removal beeps (RK wrkc24_2: "beeps when the
  device is configured and loaded"; "Disable PC card sound effects"), the
  warning dialog for a card removed before it was stopped ("Display warning
  if card is removed before it is stopped"), and the Global Settings tab
  (card services memory window, automatic selection).

## 9. 16-bit card drivers

`pccard_drivers.c` registers the CiukiOS 16-bit drivers with `ds.c`. Round 1
registers none (the host tests register a test driver written as pcnet_cs and
serial_cs use the API). The Linux v6.12 `pcnet_cs.c`, `3c589_cs.c`,
`serial_cs.c` and `pata_pcmcia.c` are vendored for round 2: pcnet_cs and
3c589_cs over the netlinux layer (`src/kernel/drivers/netlinux`, which
already builds lib8390), serial_cs over the 8250/COM driver, pata_pcmcia over
the ATA layer.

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
   `pccard: PCMCIA card inserted into slot N`, Device Manager row with the
   card's product string (no driver in round 1: "No driver for this PC Card
   function"), Stop through call 107, removal.
4. A CardBus card: the function in Device Manager as a PCI row with BARs in
   the windows and the bridge's IRQ; a CardBus NIC handled by a native driver
   or the NDIS host; Stop and surprise removal stop the driver first.
5. Resume from standby with a card inserted (yenta's suspend/resume ops are
   compiled; the CiukiOS power path does not call them yet: section 12).

## 12. Remaining after round 1

* The taskbar icon, beeps, removal warning and Global Settings (section 8);
  the 16-bit drivers (section 9).
* Power management: `cs.c`'s socket suspend/resume and yenta's
  `yenta_dev_suspend_noirq`/`resume_noirq` are compiled but not called by
  the CiukiOS standby path.
* A PCI-PCI bridge on a CardBus card.
* The CIS bin attribute and the other sysfs writes are not exposed to users.
