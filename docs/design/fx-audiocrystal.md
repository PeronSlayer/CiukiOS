# Crystal PCI audio integration contract

The fx-audiocrystal directive requires two independent transports. Match Linux
v6.12's PCI IDs: 1013:6005 (CS4281) and 1013:6001/6003/6004 (CS46xx).
CS4297/CS4299 codec IDs alone never select either transport. This source pin is
the audio matrix's explicit v6.12 pin, overriding the common graphics pin.

Primary research:

- [Linux CS4281](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs4281.c):
  AC-link/DLL startup, four DMA engines, FIFO slots, half/terminal interrupts,
  rate conversion, codec transactions and power sequencing; no DSP firmware.
- [Linux CS46xx](https://github.com/torvalds/linux/tree/v6.12/sound/pci/cs46xx):
  retain the complete NEW_DSP loader, symbol relocation, SCB/task construction,
  PCM, codec and board amplifier/CLKRUN routines. BA0 and the four sparse BA1
  banks have independent bounds; BAR1 is not a second AC97 register port.
- [ALSA firmware](https://github.com/alsa-project/alsa-firmware/tree/v1.2.4/cs46xx):
  the README traces these modules to Linux 3.12. The five cwc*.h files have no
  individual copyright/licence notice; the distribution has a GPL-2.0 COPYING.
  Record this distinction explicitly; the GPL driver notice is not a separate
  Cirrus firmware redistribution grant. Qualification/publication must retain
  this unresolved provenance question for the lead.

The existing backend.c/voice.c seam owns PCI resources, pin generations,
copied playback/capture, mixer policy, IRQ membership and quarantine. Crystal
glue must use that seam and compile upstream hardware algorithms through a
private compatibility adapter. No public ABI extension is needed. ALSA device
registration/procfs/OSS mmap/gameport interfaces are not native public APIs;
base service is signed little-endian stereo PCM at 48 kHz. Software mixing
remains in the existing engine. Extra upstream channels and digital/MIDI
controls must not be advertised by this base transport.

Admission requires assigned, aligned, nonoverlapping 32-bit memory BARs,
firmware-enabled memory decoding, a qualified INTx route and an idle device.
Claim and map before writes; pin DMA before programming its address. Delays
are finite and use the backend clock. Reject missing/invalid firmware before
DSP start. No panic on allocation, mapping, codec or device failure.

An IRQ acknowledges only this controller's source. Exhaustion inhibits
playback without restarting it; capture remains independent. Stop proves
engine disable and stable cursor before releasing pages. Any uncertain stop
retains pins, mappings and claims through existing quarantine. Suspend retains
ownership, mutes and stops; resume rebuilds the upstream DSP/controller state
and proves a fresh silent transport before READY.

Host admission requires an independent numeric register/DMA model for both
families, negative BAR/codec/firmware/timeout/stop cases, copied capture,
IRQ isolation and target compilation. Existing audio regression remains green.
Host models cannot establish analog routing or audibility: real boards/tester
logs must cover playback, capture, mixer, shared INTx, suspend/resume and DSP
startup. QEMU and canonical builds are lead-only.

The implemented CS46xx bridge retains Linux's indirect PCM helper. The DSP
hardware modulus is at most 1024 dwords (4096 bytes), as defined by
`DMA_RQ_C1_SOURCE_MOD1024`; it cannot inherit the other controllers' 134-ms
late-worker budget merely by publishing more software periods. Reject a
21-ms gap before indirect arithmetic, check raw pointer bounds and queued
bytes, and copy only in service context. The lead must qualify scheduling
under the intended graphics/game load or explicitly direct a shared real-time
service change. This port does not claim that the 32-KiB software queue removes
that physical service constraint.

Pristine sources and separate build copies preserve an auditable patch set.
Sanitizer evidence required five unsigned-shift fixes (two CS4281 bit macros,
CS46xx capture/SRC ratios, and DSP volume packing). No sanitizer suppression
is used for these operations. ALSA's original firmware generator is the byte
oracle for the deterministic packer, including decimal segment lengths.

The host model exercises both controller paths through production backend
allocation/proof/IRQ/teardown, the complete NEW_DSP loader and SCB creation,
copied capture/reopen, native suspend/resume, PCI BAR and PM-capability rejection,
DLL/codec/no-progress failures, and retained quarantine on a swallowed stop or
DSP unlink. Fixture-only external reset clears negative cases; production
exposes no quarantine reset path. ACPI CLKRUN access requires a registry lease
and original-value restoration; an incompatible existing owner refuses admission.

Round 2 lifecycle/build completion: compile the Linux CS46xx PCI registration
unit as well as every hardware/NEW_DSP unit in its upstream Makefile. Native
admission replaces Linux device publication; the Linux probe is compile-checked,
not invoked to publish unsupported ALSA endpoints. Keep this distinction in the
patch inventory and symbol oracle.

The upstream [CS46xx hardware-stop/free sequence](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs46xx/cs46xx_lib.c#L2844)
and [CS4281 free sequence](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs4281.c#L1268)
write stop/power registers without returning a proof result. Before destructive
private-state cleanup, the native adapter must run that same hardware sequence,
check DSP RUN/clock or DLL/power readback, and clear/read back PCI bus mastering.
A failed proof retains private stream state as well as DMA pins and mappings.
Cleanup must remain idempotent if a later CLKRUN restore fails. Partial mapping
failure must not call hardware-stop through incomplete upstream region tables.
Register mapping bounds use subtraction only after checking size against the
BAR limit. Host faults cover each of these ownership boundaries and the
CS46xx service deadline; physical cadence qualification remains lead-owned.
Install the Crystal codec callbacks before shared codec policy can change
hardware, so an initialization failure rolls back through the same MMIO codec
bus. The CS4281 pcim mapping service must return allocation failure before
upstream create proceeds, rather than deferring mapping until table lookup.
