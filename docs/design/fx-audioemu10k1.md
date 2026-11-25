# EMU10K1 / Audigy upstream transport contract

The fx-audioemu10k1 lane replaces the existing adapted engine with Linux
v6.12, the release pinned by the Crystal and Maestro3 audio adapters. Preserve
the entire `sound/pci/emu10k1/` directory and the matching kernel/UAPI headers
as exact inputs, with per-file hashes and a deterministic source archive.
Native platform glue is private to the kernel; no syscall or SDK change is
needed. Every source substitution belongs in `third_party/linux-emu10k1/PATCHES.md`.

Professional E-MU models in the capability table retain upstream FPGA loading
and dock/clock work. Firmware is an optional external installation under the
system FIRMWARE folder, limited to the six upstream `emu/*.fw` names and a
256 KiB maximum per image; absence refuses that board before audio starts.
These separate firmware binaries are not redistributed in the Linux source
archive. Deferred work uses the native bounded worker and retains a static
context token until cancellation; it never queues a pointer to freed chip
storage. Native teardown serializes with any running callback before freeing.

## Primary research and decisions

- [Upstream Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/Makefile)
  defines the core, P16V, separate EMU10K1X module, optional procfs and optional
  sequencer synth units. Keep these distinctions: native copied PCM does not
  publish Linux procfs, hwdep, sequencer or rawmidi endpoints.
- [emu10k1_main.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_main.c)
  supplies the whole ordered `snd_emu_chip_details` table, including subsystem
  and revision precedence, CA0151/P16V and CA0108/P17V initialization, external
  SPI/I2C codecs, EMU FPGA firmware, initialization, teardown and PM save/restore.
  Use that table directly; do not replace it with a second partial board list.
- [emufx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emufx.c)
  constructs and loads the default FX8010 DSP program. Execute this upstream
  loader rather than the old generated passthrough instructions.
- [emupcm.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emupcm.c),
  [p16v.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/p16v.c),
  [memory.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/memory.c),
  [irq.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/irq.c)
  and [emumixer.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emumixer.c)
  own the voice/ADC and P16V transports, page table and voice allocation,
  interrupt dispatch and per-board AC97/non-AC97 controls. Native glue retains
  these hardware algorithms and their ordering.

## Ownership and failure

Use the existing backend claim/pin/IRQ chain. Admit only assigned bounded BARs,
qualified INTx and an idle D0 device. Allocate and pin every DMA object before
upstream programs its physical address, enforcing the upstream chip mask.
Maintain per-device contexts, including auxiliary playback devices. Keep every
allocation reachable until stop and PCI bus-master disable are proved. Failed
or refused initialization leaves the controller silent; uncertain teardown
quarantines resources. There is no new panic path.

Interrupt sources remain disabled until the native IRQ chain is attached;
silent-DMA proof does not enable them. P16V publication guards its complete
1024-frame period ahead of the cursor.

The native service uses upstream PCM open, parameters, prepare, trigger and
pointer callbacks; it validates pointers before ring arithmetic. Capture
copies from pinned buffers through the existing voice API. Base output is
stereo S16_LE at 48 kHz; the Audigy 2 P16V path also executes 24-bit-in-S32_LE
playback through a private conversion buffer. Shared native volume policy must
reach the upstream AC97 or board-specific mixer path, never assume AC97 exists.
Suspend/resume retains ownership and follows upstream register/DSP save and
restore before proving a new silent transport.

DOS VMs retain virtual SB16/OPL3 rendered into the native mixer. Linux's
EMU10K1 driver does not implement the DOS real-mode Creative SB emulation
driver; its MPU401/rawmidi and optional wavetable synthesizer are different
interfaces. CiukiOS does not select hardware legacy SB emulation on these cards.

## Round 2 build and ownership completion

The continuation explicitly requires every upstream C unit to build. Compile
the four optional procfs/sequencer units too, with matching v6.12 synth,
SoundFont and MIDI records. Linux's Makefile separates these from the PCM
module; they do not require a graphics, xddx or DRM service. Native glue owns
their private objects and implements bounded diagnostic registration and
synth creation/removal through the original driver's probe/remove and voice
operators. This adds no Linux filesystem, sequencer ABI or userspace endpoint.
Native MIDI and DOS VM rendering keep their existing service paths.

Exercise the optional algorithms in the host model, including sample loading,
voice prepare/trigger/release/free and driver removal. Suspend must terminate
private synth voices before saving hardware state. Teardown removes the synth
before upstream frees its memory header; all storage remains covered by the
existing stopped-engine/bus-master proof and quarantine rules. Diagnostic
entries are context-owned and disappear with the card.

The exact additional headers and their original Git blob hashes are recorded
in the source manifest; rebuild the deterministic selected-source archive.
The private adapter replaces Linux registration/event delivery, without
claiming an ALSA sequencer or SoundFont userspace API. The complete upstream
driver algorithms and all external references must compile and resolve.

## Verification requirements

Host tests must compare every capability row with the pinned upstream table,
exercise EMU10K1, Audigy 1, Audigy 2 rev 4/P16V and CA0108 mock PCI startup,
verify DSP instruction writes, DMA sample consumption, a period interrupt,
capture, failure unwinding and suspend/resume. Target compile and `nm` checks
must detect duplicate external symbols across adapters. Ledger rows remain
implemented with host evidence until real boards/tester logs establish analog
routing, audibility, capture and shared interrupt/power behaviour. QEMU, image
builds and hardware qualification belong to the lead. Sandbox ASan/UBSan runs
use the owner's `ASAN_OPTIONS=detect_leaks=0`; the lead reruns with LeakSanitizer
outside the sandbox. H1 gates are lead-only for the same sandbox limitation.

The continuation's optional units and matching headers were researched from
[the exact v6.12 synth driver](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_synth.c),
[voice callbacks](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_callback.c),
[sample transfer](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_patch.c),
[proc diagnostics](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emuproc.c)
and [emux records](https://github.com/torvalds/linux/blob/v6.12/include/sound/emux_synth.h).
The original synth module's probe/remove and hardware voice/sample algorithms
are retained. Native registration supplies ownership and voice records; generic
ALSA event dispatch, SoundFont parsing and Linux endpoint publication are outside
this hardware-driver boundary. There is no graphics-platform dependency.
Upstream DMA sample frees retire storage into the context until the global stop
proof, retaining reachability and pins across PCM activity and hardware caches.
The pre-existing allocation ceiling bounds retirement. Three unsigned-shift
build copies preserve hardware words without sanitizer suppression.
