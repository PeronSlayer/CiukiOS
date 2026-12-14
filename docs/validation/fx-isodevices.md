# fx-isodevices: generic PC device host matrix

Research and implementation checked on 2026-12-14 against
`docs/directives/fx-isodevices.md`, base `bfaa22cc0`, branch `wt/isodevices`.
This record covers host models, not a qualified ISO or hardware image.
The implementer's command/results report is `build/codex/isodevices-report.md`.

## Sources and comparison

- Windows 98 Resource Kit, owner's read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc24_1.htm` (device
  enumeration and PCI steering), `wrkc24_4.htm` (steering and audio failure),
  `wrkc30_1.htm` (UHCI/OHCI, HID, kernel mixer and sample-rate converter),
  `wrkc14_1.htm` and `wrkc15_8.htm` (TCP/IP configuration and troubleshooting).
  Windows enumerates supported devices independently, supports USB HID as
  well as legacy input, and uses the BIOS routing table to change the IRQ
  mapped to a PCI link. Missing sound/NIC is optional in CiukiOS Setup;
  it does not prevent installation. Round 2 joins the real inventory and
  input grant to that existing evaluator/navigation policy.
  The Kit documents automatic private IP addressing too; these tests
  exercise the existing DHCP implementation, not a new APIPA implementation.
- [Linux v2.6.12, arch/i386/pci/irq.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.12/arch/i386/pci/irq.c):
  `pirq_find_routing_table`, `pcibios_lookup_irq`, `pirq_enable_irq`.
  Validate the table, consult the link bitmap/router, prefer an existing
  route, otherwise choose a shareable IRQ by penalty, set level triggering
  and propagate the link to peers. No route means a reported failure,
  not an invented IRQ. The existing CiukiOS implementation is a newer
  Linux-derived version; its differences remain documented in `fx-pirq.md`.
- [Linux v2.6.12, drivers/usb/host/ohci-hcd.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.12/drivers/usb/host/ohci-hcd.c):
  `ohci_init` requests BIOS/SMM ownership with OCR, waits for IR to clear,
  refuses a failed takeover, then disables interrupts before initialization.
  It uses a five-second takeover wait. CiukiOS's existing wait is 500 ms;
  the model tests the refusal and continuing PS/2 operation at that boundary.
  These host results do not qualify slow firmware or change that timeout.
- [Linux v2.6.12, drivers/input/serio/i8042.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.12/drivers/input/serio/i8042.c):
  bounded controller reads/writes, independent keyboard/AUX ports and
  per-port failure cleanup. CiukiOS's existing set-2 decoder, mouse decoder,
  independent source ownership and common queue are the subjects of the
  new coexistence checks, including the production process input grant.
- [Linux v2.6.32, drivers/net/8139too.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.32/drivers/net/8139too.c):
  `rtl8139_open`, `rtl_check_media`, shared interrupt registration and
  allocation-failure unwind. [Linux v2.6.12, drivers/net/pcnet32.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.12/drivers/net/pcnet32.c)
  also monitors cable changes with a timer. CiukiOS's existing driver
  callbacks feed its common worker and copied lwIP handoff; cable recovery
  must preserve live rings/leases rather than re-probe the adapter.
- [ALSA 1.0.14rc3 to rc4 upstream changes](https://alsa-project.org/wiki/Changes_v1.0.14rc3_v1.0.14rc4),
  Linux 2.6 Intel8x0 fix: register the handler after chip initialization.
  The repository already carries complete, pinned Linux v6.12 audio
  providers: `third_party/linux-audioroute/UPSTREAM.json` (`intel8x0.c`,
  `via82xx.c`) and the AudioTrident import (`ens1370.c`, `ens1371.c`).
  Current Intel creation initializes the chip before requesting its shared
  IRQ; VIA creation claims regions/IRQ before chip initialization and
  propagates failures. CiukiOS's backend retains its existing ownership,
  silent-DMA proof and quarantine rules around those providers. Older
  Intel/VIA/AudioPCI full-source URLs could not be retrieved in this session;
  no claim is made that the v6.12 providers are byte-identical to Linux 2.6.

Round 2 also checked the pinned v6.12 `intel8x0.c` creation path (chip
initialization before shared IRQ registration), `via82xx.c` creation path
(region/IRQ acquisition before chip initialization, with propagated errors),
and `ens1370.c` shared-IRQ/resource setup in the repository. Older full audio
source URLs and the ALSA change-page retry were unavailable through browsing.
No Linux 2.6 byte equivalence or untested timeout change is inferred from
these newer providers.

## Round 2 implementation and evidence boundary

The round-1 matrix is superseded by the production-path fixtures below. No
production driver, ABI, SDK, feature, memory limit or fault injector changed.
The host models substitute hardware, PIC, scheduler and backing storage;
the controller initialization, interrupt callbacks, worker, DHCP, input
queue/grant, inventory builder and Setup navigation execute production code.
Exact results and outstanding qualification are in
`build/codex/isodevices-report.md`.

`tests/host/isodevices/modules.py` compiles the existing audio, network,
ATA and USB fixtures into separate ELF namespaces. `objcopy` renames symbols
and COMDAT signatures, without editing production C or replacing callbacks.
Undefined libc/host-boundary references and the test-only `iso_*` interface keep
their names. The ASan ELF-global registration guard remains common, while
ODR indicators and driver/platform state remain private. All modules retain
ASan/UBSan instrumentation. Unnamespaced intermediate provider objects are
deleted after the private library is produced, preserving the canonical
audio namespace oracle. This lets one real registry invoke four actual
device handlers without collisions between the fixtures' fake platforms.

The shared test registers `ata_pci_interrupt`, `backend_irq` (native ICH),
`irq_handler` (RTL8139) and the callback actually installed by `usb_attach`
(`usb_irq`). Independent task-file/BM, ICH bus-master, NIC ring and UHCI
status models generate every nonempty source subset. The common registry
owns sharing, dispatch, detach and quarantine. Audio is refilled between
periods so a deliberately starved mixer cannot invalidate IRQ evidence.
The common TSC is deterministic; sanitizer execution time is not a hardware
interrupt-budget measurement. Existing budget/continuation regressions stay
in the common kernel-services gate.

A BIOS model starts with IRQ line 0 or 255, all PIIX links disabled, a valid
$PIR entry permitting IRQ11 and no ACPI. Production `pci_irq_init` updates
configuration space, ELCR and the real registry inventory. That inventory
record is passed to the real RTL8139 attach path. Its routing query delegates
to that same production PIRQ instance, with the SMBIOS/QEMU fallback disabled;
its handler then receives interrupts on the assigned shared line in the same
process.

The network matrix links `drivers/net.c`, each physical driver,
`net/lwip_handoff.c`, `net/lwip/stack.c` and the pinned lwIP 2.2.1 DHCP/core.
The authored DHCP peer sees frames only when hardware executes a transmit
command or consumes a descriptor; its replies enter modelled RX memory and
travel back through the worker and production ingress callback. No direct
peer call to `net_stack_input`, replacement handoff, or frame-counter DHCP
stand-in is used. Unrelated socket/PPP service initialization is stubbed;
those subsystems retain their own full-stack gate.

NE2000 carrier stays UNKNOWN. Cable removal drops frames and completes TX
with the DP8390 abort/error status, then real DHCP timers expire the lease.
Disconnected discovery remains unbound; reconnection reacquires a lease
without recreating the NIC. This follows the error-completion treatment in
[Linux v2.6.12 drivers/net/8390.c](https://raw.githubusercontent.com/torvalds/linux/v2.6.12/drivers/net/8390.c),
`ei_tx_err`/`ei_tx_intr`: acknowledge the status and retire the failed packet;
carrier observation and a hardware reset are separate concerns. The model
uses an aborting disconnected segment, not a universal electrical model of
every RTL8029 transceiver.

The PS/2 fixture now executes `i8042_init`, including command-byte setup,
self/interface tests, mouse negotiation and the native-first D2/D3 IRQ
proof. Bytes enter port 60h/64h, raise the registered IRQ1/IRQ12 handler and
cross deferred `input_work` before decoding. It no longer assigns active
state or injects decoded bytes through `capture_at`. Stop uses `i8042_stop`.
USB-only topologies first run the native-first floating-bus absence probe
and real handback/lease release, then initialize the USB HC. PS/2 continues
after UHCI reset refusal and OHCI BIOS ownership timeout.
The installed process-grant test reads the same live production queue.

Setup receives inventory from production `devices_snapshot`, reading live
PS/2/USB/NIC/audio snapshots rather than authored `ciuki_device_record`
values. Seven actual topologies (PS/2, UHCI, OHCI, PS/2+UHCI, PS/2+OHCI,
PS/2+failed UHCI, PS/2+failed OHCI) cross ready, absent and refused optional
sound/network states. Their keys and pointer reports cross the real input
grant into `st_turn`; both input sources navigate in coexistence topologies.
Optional-device warnings and continued navigation are asserted from the
resulting inventory. No image or desktop-rendering qualification is inferred
from this host application/grant evidence.

## Matrix and reproducible gates

Commands are relative to the worktree root and run sequentially under
`nice -n 19`. The sandbox invocation explicitly supplies
`ASAN_OPTIONS=detect_leaks=0` per the implementer's authorization. Tracked
sanitizer settings remain unchanged; LSan/H1 need the lead's external run.

| Matrix row | Production path and host gate |
| --- | --- |
| ICH / VIA686 / VIA8233 AC'97 | `audio/run.sh`: native providers, mixer, DMA start/progress/IRQ/stop; nine native failure rows through `audioroute_native_ops`, prompt open refusal, stable silent service and cleanup |
| ISA SB16 / ES1370 / ES1371 | Same audio gate: actual backend/provider, mixed PCM, start/stop, absence, busy/refusal, no-progress and quarantine cases |
| No usable sound | Repeated common silent service; real absent/refused inventory reaches Setup warning |
| RTL8139 / e100 / NE2000 / e1000 / PCnet / 3c90x | `isodevices/net_stack_run.py`: each driver, DMA/PIO wire, common worker/handoff and DHCP; three disconnected/reconnected lease cycles |
| NIC absence/refusal | `net/run.sh`: offline initialization and idle worker; existing per-driver refusal/cleanup; Setup consumes actual absence/quarantine snapshots |
| PS/2 keyboard/mouse | `isodevices/run.py`: canonical full i8042 suite/resume; `usb/run.sh`: initialized controller and IRQ delivery into merged queue/grant |
| UHCI/OHCI handoff and HID | `usb/run.sh`: real HC/HID engines and legacy handoff; `setup/run.py`: live HC reports through grant to application navigation |
| Both input families / failed USB | Same gates: ready coexistence; UHCI reset failure, OHCI ownership failure, USB held-state release, surviving initialized PS/2 |
| Setup warning/navigation | `python3 tests/host/setup/run.py`: 21 live topology/state combinations, production inventory, process grant and Setup event loop |
| Shared disk/audio/NIC/USB IRQ | `isodevices/modules.py`: four actual handlers, all 15 source subsets, exclusive refusal and USB lease quarantine preserving peers |
| $PIR / no ACPI / BIOS-empty line | Same fixture: real registry plus production routing -> config/ELCR/inventory -> NIC attach and shared IRQ; original machine/router/resume matrix stays in `isodevices/run.py` |

Paths without a prefix are relative to `tests/host/`. The isodevices runner
also invokes its shared-handler and physical-NIC/DHCP gates sequentially.

## Remaining qualification

No QEMU, systemd scope, image build or hardware test is authorized here.
The lead owns external LSan/H1, canonical build, image SHA-256, acceptance
and hardware evidence. VIA AC'97, ES1371 and 3c90x require matching hardware
or an independent emulator for non-host qualification. The report lists
exact commands, QMP cable/device checks and host results. No owner decision
is required by the host-fixture work.
