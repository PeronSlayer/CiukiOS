# Baseline audio completion contract (fx-audiomore)

Directive: `docs/directives/fx-audiomore.md`. This addition records the
implementation constraints before code changes. It is not a claim that the
engines described below have been ported or qualified.

## Source selection and provenance

Use **Linux v6.12**, matching `third_party/linux-crystal` and
`third_party/linux-maestro3`. Preserve the complete selected upstream files,
their license texts and author notices, with SHA-256 values and reproducible
source snapshots in `third_party/`. Record all source changes and platform
substitutions in `PATCHES.md`. Do not label reconstructed HTML, an unverified
download, or Linux 6.1 source as byte-exact v6.12 input.

The source set must include:

- [Solo-1 `sound/pci/es1938.c`](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c),
  together with the OPL3, MPU-401 and gameport dependencies selected by its
  configuration. ES1938/ES1946/ES1969 use the single PCI ID `125d:1969`;
  these chip names are not three different PCI device IDs.
- [Vortex `sound/pci/au88x0/`](https://github.com/torvalds/linux/tree/v6.12/sound/pci/au88x0),
  including its Makefile, all chip register headers, PCM, routing, SRC, mixer,
  synth, MPU-401, gameport, equalizer, A3D and crosstalk sources. Compile the
  three upstream roots `au8820.c`, `au8830.c` and `au8810.c` separately;
  `12eb:0001`, `12eb:0002` and `12eb:0003` select those roots respectively.
- [ISA PnP `drivers/pnp/isapnp/`](https://github.com/torvalds/linux/tree/v6.12/drivers/pnp/isapnp)
  and its PnP core/resource dependencies, plus both configurations of the
  [SB16 card tables](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16.c)
  (`SNDRV_SBAWE` off and on). Match card IDs together with the logical-device
  IDs; matching only a CTL vendor prefix is insufficient. Preserve generic
  `CTLXXXX` matching semantics and non-CTL rows that are actually in this
  upstream table.
- [EMU8000 `sound/isa/sb/`](https://github.com/torvalds/linux/tree/v6.12/sound/isa/sb):
  `emu8000.c`, `emu8000_synth.c`, `emu8000_callback.c`, `emu8000_patch.c`,
  `emu8000_pcm.c`, `emu8000_local.h`, and the public upstream register/type
  headers and EMUX/soundfont dependencies required by those units. Porting
  only chip reset or detection does not implement the AWE synth.

The audit (`docs/validation/fx-audioqual.md`) compares ID tables with a cached
Linux 6.1 archive; it does not authorize substituting that release for the
complete drivers. A selective Linux 6.1 extraction is useful for dependency
research only. Recheck every resulting finding against the v6.12 inputs
before implementing it.

The local Windows 98 Resource Kit chapter 24 (`wrkc24_1.htm`,
`wrkc24_2.htm`, read-only research) distinguishes enumeration, configuration
and driver loading. Apply that distinction to ISA PnP: discovering a card
does not confer ownership of its I/O ports, IRQ or DMA channels. The upstream
[ALSA driver guide](https://docs.kernel.org/sound/kernel-api/writing-an-alsa-driver.html)
is the reference for PCM callbacks, DMA ownership and interrupt lifecycle.

## Platform ownership and bounded failure

Follow the private-adapter pattern in `src/kernel/drivers/{crystal,maestro3}`.
The existing `audio_dma_device` backend remains responsible for resource
leases, DMA allocation and pins, interrupt-chain membership, silent playback
proof and quarantine. Upstream owns hardware programming sequences. No new
syscall, SDK record or public ABI is required. The native boot loader accepts
an optional `AWE.PAT` in the system folder, containing concatenated complete
upstream SFNT patch records. It reads one bounded record at a time before the
audio worker starts. No Creative bank is distributed. Missing banks leave
SB16 PCM available; the synth needs user-supplied instruments, as upstream.
The kernel-private single-record loader is also exercised directly by host
fixtures. SF2 container conversion and bank authoring are not driver code.

Resource acquisition must precede any chip programming. Audit partial
initialization and every teardown stage: a mapping, allocation or codec
failure must unwind only resources whose idle state is established. A failed
stop/reset/configuration readback retains the device context, DMA pins,
claims and mappings. Refusal leaves bounded silence and a diagnostic reason;
there is no panic or automatic reuse of quarantined DMA.

Audit upstream polling and hardware-linked-list walks individually. A finite
outer native deadline does not bound an unbounded loop inside an upstream
callback. Add explicit, documented bounds and error propagation where needed,
without replacing complete upstream algorithms with smaller implementations.
Test stuck reads, all-ones reads, corrupt routing links, invalid cursors and
swallowed writes. IRQ callbacks may acknowledge or inhibit their own source;
they must not sleep or allocate.

### Solo-1

The current single-I/O-BAR admission in `audio/backend.c` is insufficient.
Validate and lease all five upstream I/O resources before create/probe,
including the separate DDMA, MPU and gameport ranges. Preserve upstream's
24-bit DMA limit for playback and capture. Save every changed PCI
configuration register before programming it; restore with readback after
the chip is quiescent.

Bind playback, capture and the native mixer to the complete upstream PCM and
control callbacks. Preserve OPL3 and gameport initialization selected by the
upstream configuration and report the endpoints that native code actually
exposes. Native DOS VMs continue to use the virtual SB16/OPL3 mixer path;
hardware legacy decode must not become an uncontrolled second owner.

### Vortex

Validate and lease the MMIO aperture, DMA addresses and qualified INTx route
for the selected chip. Retain chip-specific register maps and routing
constants; an AU8830 instance must not stand in for AU8820 or AU8810.
The upstream VIA/AMD AGP workaround uses a shared CPU-access lease for
PCI mechanism #1 (`CF8h..CFFh`), then the existing IRQ-serialized native PCI
service. Only the three exact bridge IDs named by upstream are eligible,
with a bridge-class header and valid identity. Save byte 42h before its first
write; permit only upstream's bit 10h set, verify the complete byte, and on
release restore only that bit with a read/modify/write, preserving other
fields. This is a private adapter over the existing registry/service; it
introduces no PCI allocator or public resource type. Failure retains the
context/lease. The native fixture must cover set, readback and restoration.

Preserve complete upstream initialization, PCM DMA, AC'97, mixer, routing,
SRC and chip-specific auxiliary engines. Adapt kernel services rather than
deleting source components from the build.

The chip roots include shared `.c` files. Give externally visible symbols
distinct chip namespaces and inspect **all three linked object sets with
`nm`**, checking duplicate definitions against each other and other linked
libraries. Static compilation of only one root is insufficient evidence.

### ISA PnP and AWE

Keep the jumpered `220h/IRQ5/DMA1/DMA5` SB16 path. The current native SB16
implementation and backend deliberately hardcode those resources; either
configure a PnP card to a permitted, exclusively claimed assignment or
generalize every affected DSP/DMA/IRQ path consistently. Merely replacing
`d->base` leaves fixed DMA ports and IRQ handler installation unchanged.

Enumeration must bound serial isolation, read-port selection, card count,
logical-device count, resource-stream size and descriptor parsing. Validate
the isolation checksum and resource-data checksum. Claim the configuration
ports and read-data port through the resource registry. Do not reset or
deactivate unrelated PnP logical devices and then claim a successful SB16
probe. Snapshot affected activation/resource registers, and keep rollback
and suspend/resume compatible with other enumerated cards.

AWE admission requires the matching EMU8000 logical device and exclusive
ownership of its port windows before touching the synth. Preserve upstream
sample RAM discovery, voice allocation, patch/sample loading, note/control
callbacks, effects, PCM support and teardown. Connect the native MIDI
service to those callbacks; registering an inert ALSA sequencer object is
not synth support. Account and release sample RAM/host buffers correctly.

The existing SB16 transport mutes the physical synth input at mixer 34h/35h.
For an admitted AWE this input must follow the native MIDI mixer line, using
CT1745's separate 5-bit stereo attenuation. Preserve the original six SB16
mixer bytes for teardown. The primary reference is Linux v6.12
[sb_mixer.c](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb_mixer.c)
(`Synth Playback Volume`). PCM-only/jumpered behavior retains its muted
physical synth input. Host evidence must check gain, mute and restoration.

For all engines, preserve the upstream suspend/resume behavior and prove
that resumed DMA uses the current rings and generations. Any necessary
platform substitution belongs in `PATCHES.md` and the validation record.

## Integration and acceptance

Register implemented engines in both primary and auxiliary selection where
the backend supports them, build recipes, device ownership, credits,
release-source classification and source-CD contents. Generate and check
the hardware ledger; retain `absent` for unimplemented functions and do not
invent QEMU or physical qualification.

| Required evidence | Host acceptance |
| --- | --- |
| Source provenance and complete build inputs | SHA-256/archive verification; exact upstream table comparison for Solo-1, three Vortex roots and both SB16 configurations |
| Bring-up per chip | Independent I/O/MMIO fixtures through production admission/create/prepare; expected registers and DMA programming |
| Playback and IRQ per engine | A real period traverses the production ring; asserted own IRQ acknowledged; foreign/all-ones source rejected |
| Capture and mixer | Captured samples, ring wrap/reopen, source/gain/mute callbacks, failed codec reads/writes |
| ISA PnP | Fixture serial isolation/checksum, card and logical-device matching, allowed-resource configuration/readback, conflicts, malformed streams, unrelated-card preservation, rollback |
| EMU8000 | Detection, sample RAM/patch upload, voice/note/control/effects callbacks and shutdown on fixture hardware |
| Lifecycle | Partial failures, stable stopped cursors, retained quarantine, upstream suspend/resume with current DMA bindings |
| Target and namespace | i686 freestanding compile/frame limit and `nm` across every engine object and linked library |

Run host tests one at a time with `nice -n 19`. In this sandbox only, use
`ASAN_OPTIONS=detect_leaks=0` as instructed, skip i386 H1 gates, and record
the exact unsandboxed reruns. QEMU, image builds, commits, integration and
hardware validation belong to the lead. QEMU smoke alone cannot qualify
engines for which QEMU provides no device model; analogue output, board IRQ
routing and actual synth/gameport behavior need real boards or tester logs.

## Source acquisition

The pinned files were acquired through GitHub's repository API after shell
DNS and browser raw downloads failed. Each response's git-blob SHA-1 was
verified before writing the selected v6.12 files; SHA-256 and the deterministic
snapshot are the release inputs. See validation for implementation evidence.

## Integration with audioroute and EMU10K1 (2026-11-25)

Preserve all complete Linux v6.12 driver roots when resolving the integration
merge. Keep Solo-1/Vortex kinds 20–23 and assign the new private EMU10K1X
kind 24, so the audiomore range predicates remain exact. No public ABI or SDK
header changes are required. Preserve both primary and auxiliary resource,
IRQ-during-stop, suspend and teardown dispatch. EMU10K1 owns its internal
pages; audioroute native controllers bypass legacy VIA descriptor allocation.

The [ALSA driver guide](https://docs.kernel.org/sound/kernel-api/writing-an-alsa-driver.html)
was rechecked online for resource ownership, component cleanup and IRQ/DMA
lifecycle. The pinned v6.12
[Vortex Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/au88x0/Makefile)
and [EMU10K1 Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/Makefile)
were compared locally with the independent build recipes: all three Vortex
roots and every EMU10K1 unit remain compiled. Online retrieval of these exact
tag URLs was unavailable in this session; no source pin or upstream code is
changed. Retain both source/notice catalogues, every test group and the union
of hardware-ledger rows; regenerate and check the ledger after resolution.

## Round 2 inventory completion (2026-11-25)

The integration report's five missing import classifications can be resolved
from the existing build inputs without choosing a new distribution policy.
The kernel recipe compiles the native forcedeth, r8169 and SiS900 adaptations,
the pata_amd timing adapter and the SiS DDX composition. Their pinned source
trees, original notices and licences already exist. Classify all five as
binary inputs, include their complete trees in `CIUKIOS.ZIP`, and install
the listed notices through `desktop_license_payloads()`. This applies the
existing release inventory's corresponding-source rule; it does not expand
any driver's admitted hardware or claim runtime qualification.

The original-file notices and each import's `PATCHES.md` establish the exact
licence/source mapping. Preserve the audio v6.12 pins and all complete build
roots. Recheck upstream ownership/cleanup guidance in the
[ALSA driver guide](https://docs.kernel.org/sound/kernel-api/writing-an-alsa-driver.html)
and use the existing source/archive and `nm` oracles for byte identity and
combined-library namespace evidence. No graphics ABI or shared GPU service
is needed to finish this audio lane.

The GitHub connector successfully retrieved the exact v6.12 primary sources
in this round after browser URL fetches failed. The
[Vortex Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/au88x0/Makefile)
confirms three independent chip roots;
[es1938.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c)
confirms its single 1969h ID, 24-bit DMA and native PM callbacks;
[isapnp/core.c](https://github.com/torvalds/linux/blob/v6.12/drivers/pnp/isapnp/core.c)
confirms serial isolation and descriptor parsing;
[sb16.c](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16.c)
confirms the distinct SB16/SBAWE card/logical-device tables. The
[SB Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/Makefile)
and [emu8000.c](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/emu8000.c)
confirm all five EMU8000 units and exclusive ownership of its three windows.
These checks support retaining the current complete build composition and
ownership adapters; they do not require another source patch or ABI.

## Integration round 2: Trident and AudioPCI (2026-11-25)

Preserve Solo-1/Vortex kinds 20–23 and EMU10K1X kind 24; assign SiS7018
the unused private kind 25. All comparisons use the named constants, keeping
the audiomore range exclusive. This supersedes the incoming Trident design's
private numbering choice (SiS7018 20, EMU10K1X 21) for the combined tree;
there is no public ABI or SDK change.

Retain the complete incoming `es137x.c` dispatch to the AudioPCI adapter,
including upstream MIDI operations. The earlier subset must not coexist
with its replacement. Preserve all primary/auxiliary dispatch and teardown
ownership: each port's IRQ acknowledgment while stopping, Solo-1's 24-bit
DMA allocation, SiS7018's DMA-zone allocation, EMU10K1's own internal pages,
and audioroute's exclusion from legacy descriptor allocation.

Rechecked the [ALSA driver guide](https://docs.kernel.org/sound/kernel-api/writing-an-alsa-driver.html)
online for component cleanup and resource ownership. The GitHub connector
retrieved the exact Linux v6.12
[Trident Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/Makefile),
[ES1371 wrapper](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1371.c)
and [Vortex Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/au88x0/Makefile):
the repository recipes must keep all three Trident units, both AudioPCI
configurations and all three Vortex roots. ES1371 includes `ens1370.c`, so
the combined target-object `nm` oracles must verify external-symbol isolation.
Retain every test group/object, source-CD/release inventory entry and notice,
then regenerate/check the hardware ledger without upgrading evidence tiers.

The combined release inventory declares notices for the retained audio
imports that are absent from `desktop_license_payloads()`. Map the exact
existing notice/licence sources for audioroute, audiotrident, EMU10K1,
Crystal and Maestro3 into the image, retaining audiomore's current mappings.
Include Crystal's existing firmware COPYING and Maestro3's existing firmware
WHENCE verbatim; this changes no licence statement or firmware admission.

The integration inventory check also exposes four already tracked binary
inputs absent from both parent release catalogues: libdrm-2.4.110-radeon,
linux-radeon-6.1.100, linux-vmwgfx-6.1.100 and xf86-video-vmware-13.4.0.
Their existing Gallium, Radeon KMS, vmwgfx and VMware DDX recipes compile
them; their original notices establish the licences. Complete the existing
binary/source-CD classifications and matching credits/installed notices,
as in the preceding inventory reconciliation. This selects no new driver
scope, hardware evidence tier, firmware admission or publication policy.
