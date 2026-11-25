# Trident and Ensoniq upstream audio integration

The fx-audiotrident lane replaces the adapted Trident and AudioPCI engines
with Linux v6.12 hardware units, matching the existing Crystal/Maestro3 pin.
Private adapters implement platform services; no native public ABI changes.

## Primary sources and decisions

- [Trident Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/Makefile),
  [registration](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/trident.c),
  [hardware/PCM](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/trident_main.c)
  and [memory](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/trident_memory.c):
  retain all three units, DX/NX/SiS7018 initialization, voice allocation,
  playback, capture, mixer, interrupt and power handling. NX's translation
  table and silent page require owned DMA memory, never a fabricated address.
- [AudioPCI](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c)
  and [ES1371 build wrapper](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1371.c):
  compile both upstream configurations, preserving SRC safe-window access,
  phantom DMA, CT5880/ES1373 revision handling and EV1938 codec magic.
- [AK4531](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ak4531_codec.c)
  and [util_mem](https://github.com/torvalds/linux/blob/v6.12/sound/synth/util_mem.c)
  supply the upstream codec and memory helpers used by those units.

Preserve pristine inputs and archive/hash/notices under third_party. Document
all build-copy changes and compatibility substitutions in PATCHES.md.
ALSA publication is private: the native engine exposes stereo signed 16-bit
48-kHz playback and copied capture through the existing backend. Shared
AC97 policy owns native master/capture controls; AK4531 uses its own bus.
Gameport follows upstream's default disabled configuration; do not claim an
unowned ISA gameport or hardware legacy SB/FM range. DOS uses virtual SB16.

Ownership remains in backend.c: claim resources and pin DMA before upstream
initialization. Bound every port/config access and allocation. Reject an
absent, powered-down or active firmware engine before destructive writes.
IRQ handling must qualify the controller source, acknowledge through upstream,
and avoid sleeps. Stop must prove enable bits clear and a stable valid cursor;
release must prove disabled DMA/interrupts and bus master before freeing any
private state or restoring saved configuration. Failed proof retains context,
DMA and claims in quarantine. No panic path. Suspend uses the backend's
stop/rebuild protocol and retains ownership throughout.

## Evidence required

Host: equality with upstream ID/revision tables; independent mock PCI/register
bring-up per chip; playback period and interrupt per engine; capture, codec,
stop/failure unwinds; kernel-target compilation and nm symbol namespace audit.
Existing subset tests remain regression evidence where their assertions still
apply; superseded programming assertions must have an explicit explanation.
QEMU AudioPCI evidence belongs to the lead. Trident/SiS, analogue routing,
capture quality, shared IRQ and suspend need real boards or tester logs.

## Implemented platform mapping

`src/kernel/drivers/audiotrident/` compiles the three Trident Makefile units,
both AudioPCI configurations (including the upstream `ens1371.c` wrapper),
AK4531 and util_mem. Native creation invokes the same hardware/mixer/PCM
routines as probe, without Linux's static module-instance counter, so resume
can rebuild. Trident's synth voice allocation and NX TLB helpers remain in
use. Extra PCM/IEC958 endpoints and Linux procfs/control publication stay
private; no native API advertises these additional endpoints. The default
upstream gameport-disabled configuration is used. Trident MPU401 has no new
native endpoint; AudioPCI's existing output endpoint uses upstream UART ops.

Four bounded contexts cover the primary and two auxiliary devices. The
selected service context is associated with the current kernel task; another
audio task may sleep/yield without replacing its allocator/clock context.
IRQ cursor/ack/inhibit resolve context by device or claimed port and do not
change service selection. ALSA mutexes map to native mutexes; spinlocks save
interrupt flags. Native preemption remains active during upstream's finite
poll loops (`cond_resched` is a pause, not an added millisecond delay per
poll). An initialization error inhibits further upstream hardware writes
until teardown; this prevents an SRC timeout from enabling an incompletely
initialized converter. A missing optional SiS secondary codec remains
nonfatal as upstream intends.

The native transport uses DAC2 in both AudioPCI configurations. Upstream
assigns DAC2 to PCM1 on ES1370 and PCM2 on CHIP1371; the bridge preserves
that distinction. ES1370's exact 44.1 kHz divider and existing native
resampling are retained for playback and capture. Other engines use 48 kHz.
AudioPCI playback has its upstream 32-bit DMA range; Trident has 30 bits.
Private TLB/silent/phantom buffers are allocated in the existing DMA zone,
claimed and pinned separately, with all failures retained for safe unwind.
This changes no system memory limit or hardware baseline requirement.

Pristine source hashes and the deterministic snapshot are independent of
`port/` build copies. The only source edits make register-packing shifts
unsigned; the exact transformation and every changed line are recorded in
PATCHES.md and checked by a host oracle. This preserves i686 register words
while removing upstream C signed-shift undefined behavior. No sanitizer
suppression is used for these operations.

## Integration with audioroute and EMU10K1

Retain all three complete ports and their build units, model groups, source
catalogue and credits. The upstream Makefiles and CHIP1371 wrapper linked
above remain the source of the Trident/AudioPCI unit lists; the
[EMU10K1 Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/Makefile)
independently requires its core, P16V, synth and EMU10K1X units.

Resolve the private backend-kind collision by preserving SiS7018 as 20 and
assigning EMU10K1X 21. These are kernel-private dispatch values, with no
public ABI or SDK change. Keep each port's DMA and teardown ownership:
EMU10K1 allocates its own descriptor pages, audioroute native operations
bypass the legacy descriptor allocator, and Trident/AudioPCI and audioroute
may acknowledge their owned interrupts while stopping. Keep implemented
ledger entries from both ports, without upgrading their evidence tiers.
