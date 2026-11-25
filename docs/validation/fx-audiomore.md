# Additional baseline audio engines — fx-audiomore

Recorded 2026-11-25 after running `date`. Worktree `wt/audiomore`.
Implementation and host evidence only; no image, QEMU or physical-board
qualification was performed. The design is `docs/design/fx-audiomore.md`.

## Sources and decisions

Linux **v6.12** matches the existing Crystal and Maestro3 adapters. Original
files were acquired from the tag through GitHub's repository API, verified
against its git-blob SHA-1 values, and pinned with SHA-256. The source archive
is an exact deterministic selection, not a full Linux release archive.

Primary sources researched and checked against the implementation:

- [ESS Solo-1 es1938.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c):
  one ID, five BARs, 24-bit DMA, actual capture-copy skew and PM register list.
- [Aureal au88x0](https://github.com/torvalds/linux/tree/v6.12/sound/pci/au88x0):
  all three build roots, chip maps, PCM/routing/SRC, AC'97, MPU401, gameport,
  synth, A3D, equalizer, crosstalk and exact VIA/AMD bridge workarounds.
- [ISA PnP core](https://github.com/torvalds/linux/blob/v6.12/drivers/pnp/isapnp/core.c)
  and [ISA PnP specification 1.0a](https://ieeemilestones.ethw.org/w/images/7/7f/PNP-ISA-v1.0a.pdf),
  especially 6.2.2.11: a zero end checksum explicitly omits checksum checking;
  a nonzero checksum must sum correctly. Isolation still validates its CRC.
- [SB16/SBAWE tables and PnP probe](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16.c):
  both card-table configurations, card plus logical IDs, AWE preference and
  resource options. Preserve the native fixed tuple only when permitted.
- [EMU8000](https://github.com/torvalds/linux/tree/v6.12/sound/isa/sb),
  [EMUX/soundfont](https://github.com/torvalds/linux/tree/v6.12/sound/synth/emux),
  [MIDI event parser](https://github.com/torvalds/linux/blob/v6.12/sound/core/seq/seq_midi_event.c)
  and [SFNT interface](https://github.com/torvalds/linux/blob/v6.12/include/uapi/sound/sfnt_info.h):
  retain actual RAM discovery, sample upload, voice allocation, notes,
  controllers, SysEx/effects, PCM ops and teardown. Native banks use SFNT
  records, rather than treating a SoundFont 2 container as a patch record.
- [SB mixer](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb_mixer.c):
  CT1745 Synth Playback Volume is independent from PCM. Enable AWE's physical
  synth input at 34h/35h and apply the native MIDI line's stereo gain/mute.
- [PCI identifiers](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h),
  [OPL3](https://github.com/torvalds/linux/tree/v6.12/sound/drivers/opl3),
  [MPU401](https://github.com/torvalds/linux/tree/v6.12/sound/drivers/mpu401),
  and [ALSA driver callbacks](https://docs.kernel.org/sound/kernel-api/writing-an-alsa-driver.html).

The owner's read-only Windows 98 Resource Kit chapter 24
(`wrkc24_1.htm`, `wrkc24_2.htm`) distinguishes enumeration, configuration and
loading a driver. The PnP adapter accordingly requires native leases before
activation and preserves unrelated logical-device assignments. No book text
or private media was copied into tracked files.

The full 92-file hash inventory is `third_party/linux-audiomore/UPSTREAM.json`.
Archive SHA-256:

```
eb17857aede142dcce59ba9b9b808519d65ec624e30b41221d41f67fe9e56b7b
```

## Implemented behavior

| Engine | Host-tested behavior |
| --- | --- |
| Solo-1 125d:1969 | Actual upstream probe, OPL3/gameport/MPU initialization, playback period and IRQ, capture/reopen and wrapped one-byte-skew copy, mixer, over 32768 pointer polls, native MIDI/all-notes-off close, upstream PM/rebind, stop/quarantine and silent-proof rejection |
| AU8820 12eb:0001 | Complete chip root and shared components; playback/capture/reopen, AC'97, MPU MIDI, own/absent IRQ, native resume reconstruction and fresh DMA proof, retained stop quarantine |
| AU8830 12eb:0002 | Same coverage through its distinct register map, including the full A3D/equalizer/crosstalk build |
| AU8810 12eb:0003 | Same coverage through the actual Advantage build and register map |
| Vortex bridge workarounds | VIA 8305h/8598h and AMD 7007h, on each Vortex root: actual upstream latency/workaround path, CPU-access lease, readback, masked restoration preserving unrelated changes; swallowed-write refusal and cleanup |
| SB16 ISA PnP | Complete upstream isolation/parser and both exact tables; serial/resource checksums including optional zero, allowed fixed-tuple configuration, missing-lease refusal, AWE windows, unrelated-card preservation, readback failure and rollback |
| AWE EMU8000 | PnP activation, actual detection/RAM sizing, SFNT sample upload and byte comparison, instrument mapping, native MIDI note/controller/release, physical synth gain/mute/original-mixer restoration, malformed-patch refusal, bounded stuck-memory failure and cleanup |
| Native gameport | Borrowed audio lease, sampling publication, withdrawal, retained lease and retired HID generations; upstream raw/cooked callbacks retained |

The existing complete audio suite also exercises the native SB16 DAC/ADC,
DMA5/DMA1 arbitration, playback periods, IRQ acknowledgement and quarantine.
No engine uses hardware legacy decode for DOS VMs; they retain the native
virtual SB16/OPL mixer path.

Every new adapter unit exports only `audiomore*` globals. The `nm` oracle
checks all three roots together, library references and other compiled
objects/libraries. It also compiles eight changed integration units under the
i686 freestanding, no-FPU and 4 KiB frame rules.

## Verification

Commands ran sequentially with `nice -n 19`. The explicit sandbox exception
was `ASAN_OPTIONS=detect_leaks=0`; ASan/UBSan remained enabled. H1 execution
was skipped as requested.

| Exact command, from worktree root | Result |
| --- | --- |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/audio/run.sh` | PASS, 21/21 groups; production fixture 58,964,991 assertions overall, including the new engine fixtures. Includes PnP, source, target and namespace groups. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/joystick/run.sh` | PASS, 4/4 groups; borrowed lease/withdrawal/generation regression included. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py generate` | PASS, 93 families / 696 ID entries; existing evidence retained (zero entries here). |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py check` | PASS; no invented physical or QEMU evidence. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_hwledger tests.host.test_credits` | PASS, 23 tests. The credits source index now includes the previously omitted retained trees. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_release_beta.RepositoryInventoryTests.test_binary_imports_are_carried_by_the_cd_catalogue tests.host.test_release_beta.RepositoryInventoryTests.test_named_new_imports` | PASS, 2 tests. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/audio/audiomore_target_run.sh` | PASS, 30 driver units and 8 integration units; 237 private globals, 40 other objects/libraries, no duplicate definitions, private references resolved; all 92 original files/archive/patch and both PnP tables verified. |
| `nice -n 19 python3 -m py_compile scripts/build_image.py scripts/build_kernel.py scripts/hwledger.py src/kernel/drivers/audiomore/build.py tests/host/audio/audiomore_sources.py tests/host/audio/audiomore_symbols.py` | PASS. |
| `git diff --check` | PASS. |

Final audio/source/target evidence supersedes the earlier focused iterations.
No public ABI or SDK header changed; the ABI-layout/API-reference update rule
was therefore not triggered. Added declarations are kernel-private.

## Limits and evidence the lead still needs

- Native clients use stereo S16_LE 48 kHz rings, as the established adapter
  profile. Complete upstream auxiliary PCM/control code is retained; no Linux
  ALSA userspace ABI is exposed. EMU8000 wave-PCM ops remain in the driver;
  native PCM playback/capture uses SB16.
- One Solo/Vortex/AWE adapter context is admitted at a time. A simultaneous
  second new-family adapter returns EBUSY. Other audio families keep their
  independent contexts.
- PnP assignments must permit 220h/IRQ5/DMA1/DMA5. The jumpered fallback remains.
  Configuration-port leases last for the boot. Native INTx qualification is
  still required; this lane does not add unrelated chipset PIRQ decoders.
- A user-owned bank is optional: system-folder `AWE.PAT`, concatenated SFNT
  records, at most 1 MiB per record and 32 MiB/4096 records per stream. No bank
  is shipped. AWE synth/RAM suspend is unsupported upstream; this configuration
  explicitly refuses system suspend. Solo uses upstream PM; Vortex rebuilds.
- Outside this sandbox, rerun audio/joystick with default LeakSanitizer and
  the requested broader i386 H1 gates. These are deferred evidence, not
  implementation decisions or reasons to stop work.
- The lead owns review, tracking/commit, canonical build/image and hardware
  evidence. The new source classification is supplied; the full tracked-import
  equality check must be rerun after the lead tracks this directory (this
  implementer is forbidden to stage files). Existing unrelated release-import
  classifications are outside this audio change.
- Real boards/tester logs must establish analogue playback/capture, mixer
  response, IRQ routing, DMA stability, suspend/resume, joystick electrical
  behavior, and AWE instrument/effect output. Retain serial/disk logs and the
  exact image SHA-256. QEMU integration evidence cannot establish those board
  paths by itself.
