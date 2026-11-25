# Changes to upstream

The `upstream/` and `firmware/` inputs are byte-exact snapshots at Linux
v6.12 and ALSA firmware v1.2.4. `ciuki/` retains complete build copies. Only
these source expressions differ:

| File in ciuki/ | Change | Reason |
| --- | --- | --- |
| cs4281.c | `BA0_HISR_INTENA` and `BA0_FCR_FEN`: `1<<31` to `1u<<31` | Unsigned register bit; UBSan found signed left-shift overflow. |
| cs46xx/cs46xx_lib.c | `48000 << 16` to `48000u << 16` | Capture ratio uses unsigned arithmetic. |
| cs46xx/dsp_spos_scb_lib.c | `rate << 16` to `(u32)rate << 16` | SRC ratio uses unsigned arithmetic. |
| cs46xx/dsp_spos.h | `0xffff - left` to `0xffffu - left` in the packed volume word | Preserve the intended 32-bit bit pattern without signed shift overflow. |

No sanitizers are disabled for these expressions. The original conversion
utility and firmware words are unchanged. `firmware.inc` is a deterministic
serialization, checked against the original ALSA executable generator.

# Platform substitutions (outside upstream code)

- Linux PCI/device/IRQ registration maps to the existing native backend's
  registry claims, firmware route checks, pin generations and IRQ chain. The
  Linux PCI probe file is compiled as an ID/probe reference alongside every
  upstream Makefile unit; native admission selects the controller. Its Linux
  publication function is never invoked. No Linux module loader is exposed.
  CS4281 pcim region mapping reports failures before upstream create proceeds;
  table lookup returns the already established mappings.
- All hardware functions in CS4281 and CS46xx's library/NEW_DSP/SCB units are
  compiled. Native stereo 48-kHz PCM uses the upstream ops; CS46xx uses the
  complete upstream indirect PCM helper over a pinned 4-KiB hardware ring and
  Ciuki's 32-KiB software ring. No oversized DSP-ring encoding is invented.
- Linux slab/vmalloc requests use bounded tracked native heap/page allocations;
  DSP DMA allocations borrow already claimed/pinned pages. Firmware requests
  resolve only the five embedded, hash-checked modules.
- AC97 bus callbacks are upstream. Native codec quirks, mixer and copied
  capture use the existing shared Ciuki AC97 policy; ALSA control descriptors
  stay private. ALSA's full codec layer is not reimplemented in the shim.
  Native codec callbacks are installed before shared policy initialization,
  including its error/rollback path.
- Upstream board amplifier/CLKRUN routines remain compiled. Native board
  qualification is still required; host models do not establish speaker wiring.
- Linux procfs, OSS mmap, gameport, hardware MIDI/FM, secondary/rear/centre/LFE
  and IEC958 device publication are not native endpoints in this base port.
  Disabled service requests return unsupported; they are never advertised.
  CONFIG_SND_CS46XX_NEW_DSP is selected. The old DSP option, Linux procfs,
  gameport and Linux PM core are not enabled. Native suspend/resume retains
  claims/pins, rebuilds the upstream controller/DSP and proves silent DMA.
- IRQ completion only acknowledges/wakes. CS46xx transfer/copy occurs in the
  existing service path, with a 21-ms hardware revolution bound. A late worker
  produces an explicit failure, rather than fictitious software retirement.
- Native stop proof checks disable/unlink readback and a stable cursor before
  release. Before freeing private stream/DSP state, it also invokes the
  upstream hardware power-stop sequence, reads back clock/DSP disable, and
  disables/reads back PCI bus mastering. A failed proof retains that state,
  claims, pins and mappings via existing quarantine. Hardware-stop is skipped
  when partial construction never installed the upstream private-free callback
  (its required banks are not yet all mapped). Cleanup callbacks are cleared
  after use so a later CLKRUN restore failure cannot reenter freed state.

The native seam, rather than Linux ALSA's ABI, defines the exported base
service. This is not qualification of every upstream optional endpoint.
