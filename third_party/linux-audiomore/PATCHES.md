# Changes to the pinned sources

`upstream/` is byte-exact Linux v6.12. `UPSTREAM.json` records each git-blob
SHA-1 and SHA-256. The deterministic archive contains those originals.
`ciuki.patch` is the complete, mechanically checked diff from `upstream/` to
`ciuki/`; unchanged files in `ciuki/` are exact copies. No upstream hardware
component has been replaced by a smaller chip implementation.

Textual changes:

- `sound/pci/es1938.c` and `sound/pci/au88x0/au88x0.c`: the probe instance
  number is automatic rather than persistent static state. Native resume
  can reconstruct the same admitted device. Module defaults remain selected.
- `sound/pci/es1938.c`: both DMA-count stabilization loops have the native
  operation budget. Exhaustion records `-ETIMEDOUT`; the native cursor
  rejects the result.
- `sound/pci/au88x0/*.c`: while-loop conditions include the native operation
  budget (32768 iterations across an operation). Existing upstream lifeboats,
  register sequences, routing, SRC, equalizer, A3D, crosstalk, synth, PCM,
  mixer, MPU401 and gameport code remain. The patch also touches commented
  examples and disabled branches; they do not become executable.
- `drivers/pnp/isapnp/core.c`: include the private PnP framework; preserve
  unrelated activation when resetting CSNs; cap isolation at 16 cards; cap
  resource-stream bytes and all PIO accesses; refuse malformed/absent tags;
  accept the specification's optional zero end checksum while validating
  nonzero checksums. Descriptor assembly uses unsigned shifts, avoiding
  signed-shift undefined behavior on malformed data. Resource get/set/disable
  checks `isapnp_cfg_begin` before accessing or unlocking configuration.
  The private resource-option byte retains the 32-bit memory descriptor
  bank in bit 7 (reserved in the specification's information byte), so the
  native multi-range configurator cannot truncate it into 24-bit registers.
- `sound/isa/sb/emu8000{,_patch,_pcm}.c`: bound hardware wait/count loops
  with the same operation budget. Double-word register reads cast the high
  word to unsigned before shifting. The algorithms for initialization, RAM
  sizing, sample conversion/upload, voice programming and PCM remain intact.

# Private native services and selected configuration

The adapter is `src/kernel/drivers/audiomore/`; it is not an installed SDK.
Its symbols, the three Vortex builds and EMUX/OPL/MPU libraries are namespaced
and checked together with other compiled libraries by `nm`.

- Native PCI class/ID matching equals the four upstream IDs. BARs, D0,
  qualified INTx routes, DMA address masks and every extra aperture are
  checked before programming. Solo-1 leases all five I/O BARs and uses 24-bit
  DMA; Vortex leases/maps the full 256 KiB aperture and uses 32-bit DMA.
- PCI enable/master, IRQ membership, rings, generation/pin accounting and
  silent playback proof belong to the existing native backend. Linux's IRQ
  request registers the retained callback; native IRQ acknowledgement
  qualifies its own source before invoking the actual upstream handler.
- Vortex's exact VIA 8305h/8598h and AMD 7007h bridge workaround is retained.
  It takes a shared CF8h..CFFh CPU-access lease and uses the existing
  IRQ-serialized PCI service. Only byte 42h bit 10h may be set, with identity,
  class, snapshot and readback checks; release restores only that bit and
  preserves other bridge fields. Failed restoration retains ownership.
- Native PCM clients use stereo S16_LE at 48 kHz and 32 x 256-frame rings.
  The complete upstream ops/tables remain, including additional Vortex PCM
  devices. Capture rebinds current pages on every open. Solo-1 uses the
  upstream one-byte-skew copy callback, including its wrapping last byte.
  `hw_free` and `close` retire routing before capture pages or a card context
  can be released. Native cursor polling replaces ALSA period wakeups.
- Control callbacks are retained. Native master/mute and capture controls use
  those callbacks (Solo-1) or the upstream AC'97 bus plus CiukiOS codec policy
  (Vortex), with write readback. ALSA constraint, notification and procfs
  publication are native metadata/services, not a second ALSA userspace ABI.
- The complete upstream OPL3 library/timer/hwdep initialization is built.
  OPL3 Linux sequencer/OSS interfaces are not configured; DOS VM FM remains
  the existing virtual OPL renderer. MPU401 is the actual upstream UART
  library, including Aureal's MMIO transport; its queues/timers reach native
  MIDI endpoints. Close cancels an unsent suffix and sends bounded sustain/
  sound/note-off messages on all 16 channels before resetting the UART;
  suspend and resume retire/reopen those owners.
- Upstream gameport configuration/callbacks bind to the native analog sampler
  through a borrowed active audio lease. Withdrawal retires HID generations
  before mappings/context are released; the sampler never releases the audio
  driver's lease. Vortex retains its raw and cooked callbacks; the native
  analog transport selects raw mode.
- Solo-1 invokes its actual upstream suspend/resume callbacks, then binds and
  proves the current native ring. Vortex has no upstream PM callbacks; native
  resume closes/quiesces/reprobes and proves fresh DMA. EMU8000 has no upstream
  synth/RAM PM implementation: an admitted AWE synth refuses system suspend.
- ISA PnP uses the complete upstream isolation and descriptor parser over a
  bounded native resource framework (16 cards, 64 logical devices, 64 options
  per device, 32768 stream bytes, 500000 PIO accesses). Both unmodified SB16
  table configurations are compiled, preferring a matching AWE logical device.
  Generic CTLXXXX entries still require matching logical IDs. Unrelated
  active device assignments are read and checked for overlap, never reset or
  deactivated. Selected devices are snapshotted, configured under native
  leases, read back and restored byte-for-byte. No PnP BIOS/sysfs/procfs is
  configured. Configuration-port ownership lasts for the boot.
- PnP SB16 must permit the existing native 220h/IRQ5/DMA1/DMA5 transport.
  Incompatible option sets are refused; the jumpered path is preserved.
  An admitted AWE enables CT1745 Synth Playback Volume (34h/35h) and binds
  it to the native MIDI line; the six original SB16 mixer bytes are restored.
  Unleased legacy MPU/FM ranges are disabled on the selected PnP audio LDN.
- All five EMU8000 units and the complete configured EMUX/soundfont units,
  sample allocator and upstream MIDI byte/event processors are built. Native
  sequencer client/port callbacks dispatch into EMUX's actual voice, note,
  controller, SysEx, effects and sample functions; they are not inert ports.
  Native virtual MIDI publication replaces the Linux rawmidi file layer.
  EMU8000 wave-PCM ops are retained; SB16 remains the native PCM transport.
- `AWE.PAT`, optional in the system folder, is concatenated upstream SFNT
  patch records. Boot reads one copied record at a time before starting the
  audio worker. Each record is at most 1 MiB; the stream is at most 32 MiB/
  4096 records. No bank is redistributed; SF2 container conversion is external
  to the kernel driver. Missing instruments do not disable SB16 PCM.
- Slab requests use an accounted native heap/page allocator with 512 tracked
  allocations and a 1 MiB per-allocation bound. Larger-than-heap buffers use
  normal contiguous pages with MM_KERNEL accounting. Copied patch accesses
  are checked against the current input span/known allocations. Delays use
  the backend clock or calibrated TSC; IRQ paths do not sleep or allocate.
- One additional-audio adapter context is admitted at a time, matching the
  existing private-adapter pattern. A simultaneous second Solo/Vortex/AWE
  adapter refuses with EBUSY. Other audio families retain their own contexts.
- Poll budgets belong to each operation, not stream lifetime. IRQ work saves/
  restores the interrupted operation budget; cursor polling renews its own
  bound, including more than 32768 successive Solo capture pointer calls.
- Every uncertain hardware stop/readback retains the context, mappings,
  allocations and claims for quarantine. No new panic path is introduced.
