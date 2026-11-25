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

## Integration round (2026-11-25)

Resolved all ten directed merge-conflict files with the union of audiomore,
audioroute and complete EMU10K1 functionality. Private backend kinds keep
Solo-1/Vortex at 20–23 and assign EMU10K1X 24. Both resource and suspend paths,
source/notice catalogues, kernel objects and all test groups are retained;
EMU10K1 owns its internal pages and native audioroute skips legacy descriptors.
The audiomore fixture now returns valid ELCR F8h/DEh rather than floating FFh,
which the incoming firmware-route qualification correctly refuses. No public
ABI, SDK header, upstream source pin or panic path changes. Research and the
pre-implementation decision are in the design document's integration section.

Sequential verification at nice 19, with the user's sandbox-only
`ASAN_OPTIONS=detect_leaks=0` exception:

| Command | Exit | Result |
| --- | --- | --- |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/audio/run.sh` | 0 | 24 groups; production fixture 16,450,412 checks. Five driver namespace oracles pass, including 30 audiomore, 5 audioroute and 22 EMU10K1 target units; no external-symbol collisions. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py generate` | 0 | 94 families, 693 IDs; eight evidence entries retained. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py check` | 0 | Schema/source agreement. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B tests/host/test_hwledger.py` | 0 | 14 tests. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_release_beta.RepositoryInventoryTests` | 1 | 3/4 pass; existing non-audio import-classification omissions below. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_credits` | 0 | 10 tests. |

The release inventory omits five existing imports from both parents:
`linux-forcedeth`, `linux-pata-amd`, `linux-r8169-6.12`, `linux-sis900`,
`xf86-video-sis-0.12.0`. The lead must reconcile their classifications and
source/notice coverage; the full release inventory remains red. Audio entries
and CD coverage pass. No non-audio shipping policy is inferred here.

Exact commands/logs, source hashes and required unsandboxed LeakSanitizer/H1
reruns are in `build/codex/audiomore-report.md`, Integration round. Conflict
markers are gone; the shared index remains unmerged until the lead stages
the resolutions. No QEMU, systemd scope, image build or Git mutation ran.

## Round 2 (2026-11-25)

The remaining release inventory omissions are resolved. The five retained
imports (`linux-forcedeth`, `linux-pata-amd`, `linux-r8169-6.12`,
`linux-sis900`, `xf86-video-sis-0.12.0`) already feed the kernel build.
They now have binary classifications, complete source-CD tree coverage and
nine exact installed notice/licence mappings. This follows existing build
and licence facts; no new hardware or publishing policy was chosen. This
section supersedes the Integration round's red inventory result and request
for the lead to classify those imports.

The design addition preceded the catalogue edits. Its primary-source links
record the successful GitHub-connector retrieval of the v6.12 Solo-1, Vortex
Makefile, ISA PnP, SB16, SB Makefile and EMU8000 sources after browser fetches
failed, plus the ALSA lifecycle guide. The complete compile composition and
native ownership behavior remain unchanged. No new vendor source, source
hash, public ABI/SDK declaration or panic path was introduced.

Sequential verification at nice 19, with the user's sandbox exception
`ASAN_OPTIONS=detect_leaks=0` and ASan/UBSan retained:

| Exact command | Exit | Result |
| --- | --- | --- |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/audio/run.sh` | 0 | 24/24 groups; production fixture 16,450,412 checks. All five namespace oracles pass; audiomore: 30 i686 units, 237 globals, 99 comparison objects/libraries, no duplicate external symbol or unresolved private reference; all 92 pinned source files/archive/patch and both SB16/AWE tables pass. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 bash tests/host/joystick/run.sh` | 0 | 4/4 groups. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py generate` | 0 | 94 families, 693 IDs, eight evidence entries retained; no ledger delta. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 scripts/hwledger.py check` | 0 | Schema/source agreement; separate upstream-root evidence still applies to upstream-only families. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B tests/host/test_hwledger.py` | 0 | 14 tests. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_release_beta.RepositoryInventoryTests` | 0 | 4/4 tests; full tracked inventory and source-CD coverage now green. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B -m unittest tests.host.test_credits tests.host.test_image_payloads.ImagePayloadTests.test_cmipci_notices_are_in_the_payload tests.host.test_image_payloads.ImagePayloadTests.test_tiff_fax_notice_and_source_provenance` | 0 | 12 tests. |
| `nice -n 19 python3 -m py_compile scripts/build_image.py scripts/build_kernel.py scripts/hwledger.py src/kernel/drivers/audiomore/build.py tests/host/audio/audiomore_sources.py tests/host/audio/audiomore_symbols.py` | 0 | Recipes/oracles parse. |
| `bash -n tests/host/audio/run.sh` | 0 | Shell syntax. |
| `git diff --check` | 0 | No whitespace errors. |

A separate host audit verifies all nine declared notice files exist and
appear as exact source paths in `desktop_license_payloads()`; its complete
command is reproduced in the report. No extra persistent test script was
added for this catalogue correction.

Implementation and sandbox verification are complete. The lead retains
LeakSanitizer/H1 reruns, review/staging/merge completion, the canonical build,
permitted acceptance and real-board/tester qualification. Exact unsandboxed
commands and logs are in `build/codex/audiomore-report.md`, Round 2. No image
or physical qualification is claimed and no hardware-ledger tier was raised.

## Integration round 2 (2026-11-25)

Clock checked with `date -Is` before writing. Resolved all eight directed
conflict files, retaining the complete audiomore, audiotrident, audioroute
and EMU10K1 implementations, object lists and test entry points. Solo-1/
Vortex keep private kinds 20–23, EMU10K1X keeps 24 and SiS7018 uses 25.
The resolved `es137x.c` is byte-identical to the incoming upstream-port
dispatch. No earlier subset implementation is retained alongside it.
Primary/auxiliary dispatch, stopping IRQ acknowledgment, Solo-1/SiS DMA
allocation, EMU10K1 page ownership and audioroute descriptor exclusion remain.

Fresh sequential host evidence, all at nice 19 with the invocation-only
`ASAN_OPTIONS=detect_leaks=0` sandbox exception:

- Audio: **25/25 groups**, **16,353,344 production checks**, complete engine
  model bring-ups, period/IRQ, capture/mixer/lifecycle tests, PnP/AWE and
  freestanding i686 compilation. Every namespace oracle passes; audiomore
  checks 30 units/237 globals and audiotrident nine units/76 globals, including
  both AudioPCI configurations and the upstream included-C wrapper.
- Ledger: generate/check and **14 host tests** pass, **96 families/733 ID
  entries/eight evidence entries**. A separate parent-union audit confirms
  that every parent hardware identity and evidence entry survives; display
  labels are excluded from identity comparison. No evidence tier is raised.
- Full release inventory: **4/4 tests**. The initial check found four incoming
  graphics imports missing from both parent inventories. Existing build
  recipes/notices establish their binary classifications; their source-CD,
  credit and installed-notice entries are now complete. No graphics code,
  admission policy or public interface changed.
- Credits and the two selected existing payload tests: **12/12 tests**.
  An intermediate credits check rejected two overlong licence labels; the
  dialog labels now meet the existing 28-character bound, with full terms
  preserved in notices and release inventory.
- Exact payload-source audit: all **28 notices for ten imports** exist and
  are mapped into `desktop_license_payloads()`, without case-insensitive
  destination collisions. Includes all six retained complete audio imports.
- Python recipe compilation, shell syntax and `git diff --check` pass.

Primary-source links and the pre-implementation integration decisions are
in `docs/design/fx-audiomore.md`, Integration round 2. Vendor sources, patches,
archives and hashes did not change. No new panic path, public ABI/SDK header
change or API-reference regeneration was needed. The index remains untouched;
the lead must stage the eight resolutions. No QEMU, systemd scope, canonical
build, commit/merge or diary edit was performed. Exact commands, logs and
deferred LeakSanitizer/H1 reruns are in `build/codex/audiomore-report.md`,
Integration round 2. Hardware/image qualification remains lead-owned.
