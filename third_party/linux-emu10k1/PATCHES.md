# Upstream inputs and build copies

Every file under `upstream/` and in the source-selection archive is exact
Linux v6.12. The directory manifest's original Git blob identities were checked
against the downloaded bytes. No upstream input is edited in place.

`src/kernel/drivers/emu10k1/sources.py` reproduces the separate `patched/`
build copies. Its complete substitutions are:

- `emupcm.c`: cast `mix->attn[tmp]` to `u32` before shifting 16 bits. The
  0x8000 unity attenuation otherwise overflows promoted signed `int` under
  UBSan; the hardware word is unchanged.

- `emu10k1_callback.c`: cast the high MIDI chorus routing nibble to `u32`
  and make the 64-entry cache-invalid-size operand unsigned before shifting.
  Register words are unchanged; both operations otherwise overflow signed int.
- `emuproc.c`: make all five channel-mask left shifts unsigned. This preserves
  all register masks and removes signed-overflow UB at bit 31 in diagnostics.

# Private platform substitutions

- The wrappers compile the complete upstream core, PCI registration unit,
  FX8010 loader/default patch, mixer, P16V, voice and memory allocators,
  interrupt handling, timer, MIDI implementation, EMU10K1X, generic ALSA
  sound-memory allocator and all four optional procfs/sequencer synth units.
  Every C file in the upstream driver directory is built exactly once.
- `compat/namespace.h` gives upstream globals a private `emu_linux_` prefix.
  `nm` checks the actual included C objects against other objects/libraries.
- Native PCI admission replaces Linux device publication. It uses the entire
  ordered `emu_chip_details` table directly, including subsystem and revision
  precedence, plus EMU10K1X's distinct device 1102:0006. The native create
  accessor follows the upstream probe without its module instance counter.
- Linux procfs, hwdep, sequencer, ALSA rawmidi, mmap and channel-map endpoints
  are not native APIs. Internal mixer controls retain their upstream info,
  get and put functions, including GPR and non-AC97 board controls. No driver
  ioctl is reachable from userspace. Native DOS VMs retain virtual SB16/OPL3.
- Port access is restricted to each claimed register span (32 bytes for Live!/EMU10K1X, 64 for Audigy). Configuration reads
  use that PCI function; unexpected configuration writes fail. DMA masks are
  31 bits (Live!), 32 bits (Audigy), 28 bits (EMU10K1X). The baseline has no
  IOMMU, so Linux's widened-allocation workaround is inactive.
- Heap/virtual allocations use a bounded per-device ownership list, with
  larger allocations backed by native pages. DMA is pinned before upstream
  receives its physical address. The backend retains its original playback
  and capture rings. Every extra DMA object has a registry lease as well as a pin. PCM allocation results implement ALSA's positive-return
  remapping contract. PCM registration preserves each upstream substream.
- Native transport selects stereo S16_LE/48 kHz for the voice engines and
  eight-channel S32_LE/48 kHz for P16V, with stereo in the first two channels
  and deterministic zeroes in the others. Each published quantum is converted
  before it becomes visible to the cyclic transport. Publication protects the whole 1024-frame P16V period ahead of the cursor. S32 carries 24-bit
  hardware samples; the base native mixer supplies 16-bit source precision.
- AC97 accesses use upstream callbacks plus shared native codec policy.
  Native master volume reaches upstream GPR/P16V controls; boards without
  AC97 do not perform fictitious AC97 transactions. Copied capture uses the
  upstream PCM callbacks and the board's mixer path.
- IRQ membership stays in the native shared chain. Interrupt sources stay disabled until the native handler is attached; silent proof never enables them. The upstream handler
  acknowledges the controller; a 64-read budget bounds its P16V status loop
  and leaves an interrupt storm inhibited. No IRQ allocation or sleep occurs.
- Microsecond waits use the calibrated TSC in production; millisecond waits
  use the backend clock in thread context. The host register model supplies
  deterministic time. Assertions record a device error, never panic.
- Native suspend calls upstream DSP/register/P16V save and shutdown; resume
  calls upstream reinitialization and restore, then proves silent DMA again.
  EMU10K1X has no upstream PM implementation and uses native stop/rebuild.
- Release proves stopped engines, DSP halt and PCI bus-master disable before
  destructing upstream private state. Hardware configuration readback precedes
  final frees; a deferred-free phase retains every allocation if it fails.
  Failed stop proofs keep all pins, pages, claims and private state quarantined.

- Professional FPGA requests read only the six upstream `emu/*.fw` names from
  the system FIRMWARE folder (bounded VFS read, at most 256 KiB). These optional
  firmware binaries are not part of the source archive or image payload.
  Missing files refuse admission; loaded data stays owned by the context.
- `schedule_work` uses the bounded native worker with a static context token,
  coalescing, mutex serialization and cancellation before freeing chip state.
  Long FPGA work yields through the native worker in thread context. No queued
  argument points into freed upstream memory.

- Round 2: matching exact v6.12 emux, sequencer-device, SoundFont and MIDI
  record headers are imported with hashes. The native adapter provides private
  registration/lifecycle records, not the generic ALSA event scheduler,
  SoundFont parser, OSS, virtual MIDI or Linux ABI. `seq_kernel.h`, `seq_oss.h`,
  `seq_oss_legacy.h`, `seq_virmidi.h` and `asound.h` compatibility includes
  provide no endpoints; only forward declarations needed by the driver.
- The original synth probe/remove and all sample/voice operators are built.
  Private registration allocates 64 voice records; native suspend terminates
  and returns those hardware voices, and teardown removes the synth before
  freeing the upstream memory header. Native MIDI/DOS VM routing is unchanged.
- Proc registration retains context-owned read-only diagnostic descriptors
  (16 maximum), bounded text formatting and original binary-reader callbacks.
  These are private records with no VFS or user entry point. Debug register
  writes and CONFIG_SND_DEBUG remain disabled. The proc disassembler's closed
  string fragments use `ksnprintf` with a 32-byte bound (maximum fragment
  length 17) instead of the adapter's general 128-byte sprintf substitution.
- Upstream sample-page free retires DMA storage into its context until the
  independent global stop/bus-master proof. This avoids reusing hardware-cache
  pages while PCM is active. The existing 1024-allocation ceiling bounds
  retirement; exhaustion refuses further allocations. No released block or
  forgotten page is required to keep retired pins reachable.
