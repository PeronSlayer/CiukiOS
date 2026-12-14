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
  it does not prevent installation. This is the existing Setup policy,
  exercised here through its real hardware-page evaluator and navigation.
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

## Implementation decision

The host matrix exposed missing assertions rather than a production defect.
Keep the existing production sequences and extend their fixtures. No driver,
feature, limit, ABI or SDK was removed or changed, and no vendor code or
production fault injector was added.

An initialization failure is not always allowed to free its DMA. In the
busy SB16 DSP model, stop cannot be proved and the existing backend retains
eight pages in quarantine. Repeated audio service stays silent and does
not write the device or allocate more pages; opens fail promptly. Fixture
disposal after that simulated machine is gone is explicitly test-only.

## Matrix and reproducible gates

All commands below are sequential and run from the worktree root with
`nice -n 19`. Leak detection is inherited, except existing USB helpers that
explicitly select their own options. The sandbox report distinguishes the
unmodified USB leak gate from the scratch ASan/UBSan run without LSan.

| Matrix row | Host evidence and gate |
| --- | --- |
| ICH AC'97 | `audio/run.sh`: native Intel provider, silent proof, two-stream mixer PCM, publish/start/cursor/IRQ/stop and codec failures |
| VIA 686/8233 family AC'97 | Same suite: native VIA provider plus existing register model; mixer PCM, start/stop, codec busy/refusal, cleanup |
| ISA SB16 | Same suite: DSP/ISA DMA model, two-stream mixer PCM, playback/stop, absent device, busy DSP, progress timeout and safe quarantine |
| ES1370 / ES1371 | Same suite: complete upstream providers with independent numeric bus/DMA model; two-stream mixer PCM, start/progress/stop, absent/busy/no-progress failures |
| No usable sound device | Silent repeated common service, prompt stream-open failure, stable DMA ownership; Setup optional-device warning checks |
| RTL8139 / e100 | `net/run.sh`: attach, actual RX/TX, IRQ/refusal/timeouts, three worker-level cable cycles and traffic recovery |
| NE2000 PCI | Same suite: RX/TX/admission/timeout and worker cycles; carrier remains UNKNOWN because there is no sensor |
| PCnet / e1000 / 3c90x | Same suite: real callbacks/rings, three worker cable cycles and RX/TX recovery; existing driver refusal tests |
| DHCP and cable recovery | `python3 tests/host/lwip/run.py`: real lwIP stack, authored DHCP peer, lease/NAK/expiry/link recovery and sockets |
| No NIC | `net/run.sh`: actual offline initialization, absent public state, idle worker with no device I/O, IRQ claim or DMA |
| PS/2 keyboard and mouse | `python3 tests/host/isodevices/run.py`: canonical adapted `i8042_test.c`, normal and resume cases |
| UHCI / OHCI USB keyboard and mouse | `usb/run.sh`: existing real HC engines, firmware handoff, HID descriptors/reports, absent controllers and failure paths |
| PS/2 plus USB; failed USB | Same suite: HC init timeout and post-enumeration quarantine; held USB keys/buttons released; PS/2 wire decoding still delivers to the common queue and installed process grant |
| Setup device detection and navigation | `python3 tests/host/setup/run.py`: ready/absent/quarantined audio/NIC for PS/2, UHCI, OHCI and combined inventory; warnings, no error dialog, Next remains usable |
| Four shared PCI IRQ sources | `isodevices/run.py`: production registry chain with independent disk/audio/NIC/USB status models, every nonempty active-source subset, late disk assertion, exclusive refusal and USB quarantine with surviving peers |
| $PIR, no ACPI, BIOS left IRQ empty | Same gate: complete existing `pci_irq_test.c` machine/router matrix and resume/source-order checks; configuration writes, ELCR, inventory, holders, missing/invalid tables, bridge swizzle, assignment/refusal and Safe Mode |

Paths in the table are relative to `tests/host/` unless otherwise shown.
The four-source IRQ model validates common dispatch and lifetime semantics;
it is not simultaneous emulation of four physical chipsets. Similarly,
Setup consumes inventory records and common input events; full device-to-UI
boot timing still requires the lead's image-specific runs.

## Remaining qualification

No QEMU, systemd scope, image build or hardware test was run by this worktree.
The lead must rerun the original USB leak gate, the listed host suites with
LSan where supported, and the external i386 H1 gates before integration.
Image SHA-256, canonical build, acceptance and hardware evidence belong to
the lead. VIA AC'97, ES1371 and 3c90x need suitable hardware or an independent
emulator; the stock QEMU device set used by this repository does not cover
those rows. The detailed commands and QMP checks are in the implementation
report. No owner decision is needed for these test-only changes.
