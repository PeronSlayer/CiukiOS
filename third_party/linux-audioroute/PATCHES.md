# Adaptations

No preserved upstream source bytes are patched. Exact complete inputs are
archived. The whole Intel/VIA units are compiled through the private adapter;
working copies have the six substitutions below.

- ac97.c: extend the complete intel8x0 ID/layout table to all 23 IDs;
  use native bounded PCM, codec, IRQ and teardown services. The 440MX
  fix_nocache policy uses native UC page attributes for playback/BDL.
- audio_pci.c: adapt the complete amd756 get decoder (four nibbles at
  56h/57h). Native firmware policy reads and validates assigned routes;
  Linux's setter is intentionally unused because CiukiOS does not steer
  firmware IRQs. Include AMD-8111 746b from AMD data sheet 24674.
  Extend the nForce firmware proof to the three directed IDs.
- ac97.c/audio_pci.c: reject a floating-bus ELCR read (FFh), which cannot
  prove level triggering; Intel ELCR1/2 have fixed-zero bits. Host models
  return valid F8h/DEh register images and exercise both banks exhaustively.
- ac97.c: native read-only RCBA/D30IP/D30IR proof for ICH6/7/ESB2 from
  Intel manuals, fixed D31:F5/PIRQB for 6300ESB, and correct F3 modem peer.
- via82xx.c: accept every 3059 revision as upstream does. Native 48-kHz
  stereo DXS policy remains; 40h selects the VT8233A channel.
- vmm.c/mm.h: native atomic UC/WB service for private stopped DMA pages;
  the DMA zone stays 4-KiB mapped without changing kernel PDEs at runtime.
- voice.c/audio_backend.h/ac97.h: cache ownership retained through stop
  proof; capture and playback restore WB before physical-page release.

This is the specific routing/admission integration requested by
fx-audioroute. It does not claim that the pre-existing native AC'97 drivers
are complete unmodified ALSA ports or expose ALSA's optional endpoints.

## Whole-source adapter (round 3)

- `src/kernel/drivers/audioroute/build.py`: check the pinned source hashes and
  generate both complete units. Intel: replace the unbounded STOP/DCH wait,
  ALi STOP/CR wait and both clock-measurement stop waits (four substitutions)
  with a 10,000-read atomic budget. Floating-bus reads fail immediately;
  timeout/removal retains quarantine and never proceeds to reset. Measurement
  failure releases reg_lock before returning. Intel also makes
  ICH_ALI_SC_RESET unsigned (1u<<31), preserving the hardware bit while
  removing signed-shift undefined behavior. VIA: skip channel_reset when an
  optional device has no initialized port (one substitution), avoiding port-zero
  access for VT8233A without SPDIF. All other upstream lines remain present.
- `intel8x0.c`/`via82xx.c` wrappers: set the existing ac97_clock module option
  to 48000 for the native fixed-rate contract; reset the per-instance module
  defaults before each probe. MPU port stays at its upstream disabled default.
- `compat/`: private Linux services, real upstream AC97 struct/register
  declarations and prefixed external names. No libc/ALSA global symbol escapes.
  Optional gameport, PM codec image save and procfs are disabled as in the
  existing native audio pattern; native PM must stop and rebuild the context.
- `services.c`: callback-owned function/BAR/IRQ/DMA leases, validated windows,
  bounded allocations, complete PCM substream chains and control instances,
  fixed-rate constraints, explicit unsupported MPU endpoints. Partial cleanup
  retains all uncertain DMA leases and metadata. Config/master writes mark the
  context touched before posting, including failed readbacks. Failed stop,
  restore or DMA release leaves a permanent retained quarantine.
- `codec.c`: headless native 48-kHz stereo policy; codec identity/capability
  reads, explicit slot ownership, rate readback and complete board-quirk table
  selection delegated to the required native tune callback. Unsupported
  requested quirks fail registration even where upstream ignores the return.
  Optional surround/DRA slots are not advertised by this native binding.
- `scripts/build_kernel.py`: build the four units in the ordinary recipe;
  `tests/host/audio/audioroute_port.sh`: independent register/service model,
  canonical-flag target compilation, complete-object nm checks before GC.

Native selection is not switched by this phase. The real registry/pin/codec
callback provider, production transport lifecycle and IRQ-chain binding remain
integration work; the host model is not a replacement for those services.


## Production provider (round 4)

- `native.c`: real registry/PMM/pin/cache/config provider and per-device NORMAL
  page context; exact config-width snapshots, exclusive idle VIA MC97 borrowing,
  first-write codec journal, native board-control tuning, whole-engine stop
  proof, physical cursor guards, copied-capture detach/rebind, retained failures.
- `intel8x0.c`/`via82xx.c`: private accessors over complete upstream structs for
  codec identity, physical cursor validation and all-engine inhibit/stop proof.
  Preserved/generated upstream source bytes and the six substitutions above
  are unchanged. No new upstream fragment is substituted for a controller.
- `services.c`: reuse released DMA metadata slots on capture reopen; short
  upstream delays call the real bounded microsecond delay instead of sleeping
  under reg_lock or in IRQ context. First diagnostic format is retained.
- `codec.c`: optional platform first-write journal notification before hardware
  writes. The production provider implements it; callback-only fixtures retain
  their own restoration contract.
- `ac97.c`: share the existing layout and read-only route/modem/idle proof with
  the production provider; preserve the original CPU ELCR boundary for the
  historical transport. No routing write or new hardware admission shortcut.
- `audio/backend.c`, `audio/playback_aux.inc`, `core/devices.c`: select the whole
  controllers, preserve owner identities and Intel priority, claim the second
  Intel BAR, avoid duplicate BDL allocation, drain/rebuild IRQ membership on
  resume, and use the new cached codec identity in device inventory.
- `audio_backend.h`: private per-device controller pointer and Intel BAR metadata;
  no public ABI or SDK change. The ordinary recipe builds five units.
- Host tests compile/link both the complete controller service model and the
  real provider, exercise the production cyclic/capture/PM ownership paths,
  and run whole-object nm namespace/import checks before garbage collection.

Round 4 supersedes the preceding phase's statement that native selection was
unfinished. No preserved upstream input, archive or firmware byte was changed.

## VirtualBox engine reset (fx-vmac97)

- `intel8x0.c` wrapper: `audioroute_intel_reset` copies the channel part of
  v6.12 `snd_intel8x0_chip_init` (CR=0, then ICH_RESETREGS, on the
  `bdbars[]` engines; RR polled clear within 100 ms) and then proves RPBM/RR
  clear and DCH set. ALi is not reset there (its admission keeps the full
  idle proof). Engines that already read halted get no write (review
  rv-vmac97: upstream resets only after the AC-link reset); a running
  engine is refused before any write.
- `native.c`: runs it after the PCI command write that keeps BME off and
  before `audioroute_probe`; logs `[audio] audioroute channel_reset ...` and,
  on any failure, `[audio] audioroute probe failed ... step=... detail=...`.
- `ac97.c`: the admission refuses RPBM set instead of requiring DCH on
  Intel-layout engines; each refusal names its check.

Preserved/generated upstream source bytes and the six substitutions are
unchanged; upstream chip_init still performs its own CR=0/RR after BME.
See `docs/design/fx-audioroute.md` for the sources.
