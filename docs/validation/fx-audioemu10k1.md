# EMU10K1 / Audigy / P16V upstream port

The adapted subset is replaced by the complete Linux v6.12
`sound/pci/emu10k1/` directory, the matching kernel/UAPI headers, PCM indirect
helper and sound-memory allocator. This matches the Crystal/Maestro3 audio
pin. Contract: [fx-audioemu10k1](../design/fx-audioemu10k1.md).
Input hashes, original Git blob identities, archive and notices are in
`third_party/linux-emu10k1/`. All 22 directory files are preserved exactly;
the complete selection has 36 files, including exact synth/SoundFont/MIDI
headers. `sources.py --check` reproduces unsigned-shift safety patches in
three separate build copies (`emupcm.c`, `emuproc.c`, `emu10k1_callback.c`). No sanitizer
suppression is used for that operation.

## Primary sources and resulting behaviour

- [Linux v6.12 Makefile](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/Makefile):
  compile all core units, P16V, EMU10K1X and the generic memory allocator.
  All four optional sequencer/procfs units are built too, with private native
  registration and lifecycle glue; Linux endpoints remain unpublished.
- [emu10k1_main.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_main.c):
  use the actual ordered 47-row capability table, with subsystem/revision
  precedence, CA0151, CA0108, SPI/I2C, CardBus, E-MU and initialization paths.
- [emufx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emufx.c):
  run the complete default FX8010 patch constructor and loader. Read back all
  1024 (Live!) or 2048 (Audigy) instruction words against the words written.
- [emupcm.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emupcm.c),
  [memory.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/memory.c),
  [voice.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/voice.c):
  execute upstream PCM ops, page-table mapping and voice allocation. ALSA's
  positive buffer-allocation result means the voice table needs remapping.
- [p16v.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/p16v.c):
  Audigy 2 uses its independent eight-channel S32_LE DMA/period table. Native
  stereo is expanded into channels 0/1, with six silent channels. The transport
  uses 24-bit hardware samples; source precision remains the native mixer's
  16 bits. The 1024-frame P16V period is also its conservative publication
  prefetch guard. No public PCM format or ABI extension is introduced.
- [emumixer.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emumixer.c):
  retain upstream control info/get/put callbacks and its board-dependent
  renames. Native master reaches GPR/P16V volume, or the X codec; capture
  reaches AC97, Audigy DSP capture controls or the notebook WM8775 selector.
  AC97 policy snapshots precede upstream mixer changes and are restored.
- [irq.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/irq.c) and
  [emu10k1.c PM](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1.c):
  use upstream dispatch and DSP/register/P16V save/restore. Interrupt sources
  remain disabled during initialization/silent proof, until the native IRQ
  chain is attached. A 64-read budget bounds a stuck P16V interrupt loop.
  EMU10K1X has no upstream PM callbacks and uses proved native stop/rebuild.

Linux's [EMU10K1 header](https://github.com/torvalds/linux/blob/v6.12/include/sound/emu10k1.h)
defines hardware legacy SB/MPU/DMA/PIC trap registers and explicitly warns
against using that legacy emulation under Linux. The driver does not supply
Creative's DOS SB emulation driver. Its rawmidi and optional wavetable synth
are separate interfaces. CiukiOS keeps its existing virtual SB16/OPL3 DOS-VM
path into the native mixer. Windows 98 Resource Kit, `wrkc12_1.htm`, “WDM
Audio” (read from the owner's read-only extraction), likewise describes
software legacy Sound Blaster emulation and kernel mixing for DOS games;
this is Windows 98 behaviour, not an NTVDM architecture claim.

Professional E-MU FPGA files are optional external inputs in the FIRMWARE
folder, using only the six upstream names. The bounded VFS loader, absence
and name rejection are host-tested; these binaries are not redistributed by
this import. Dock/clock callbacks use the native worker, serialize with
teardown and cancel without queueing pointers to freed chip storage.

## Host evidence

`tests/host/audio/emu10k1_test.c` uses an independent numeric PCI/port/DMA
model through the production backend. It checks all 47 capability rows across
revisions 0–7, ordered fallback, exact admission/refusal, and these seven paths:

| PCI class | Model path |
| --- | --- |
| 1102:0002, 1102:8027, rev 6 | Live! page-table/voice/DSP/AC97 |
| 1102:0004, 1102:0051, rev 1 | Audigy 1 voice/DSP/AC97 |
| 1102:0004, 1102:2002, rev 4 | Audigy 2 ZS, P16V 24-bit playback |
| 1102:0008, 1102:1001 | CA0108/P17V initialization and DSP PCM |
| 1102:0008, 1102:2001 | Notebook SPI DAC/I2C ADC, no AC97 |
| 1102:0006 | Separate EMU10K1X playback/capture engine |
| 1102:0002, 1102:4001 | E-MU APS external ADC/DAC, no AC97 |

The model consumes mapped PCM samples/period descriptors, verifies copied
capture, dispatches and acknowledges a period interrupt, and runs native
suspend/resume. Negative cases discard DSP words, remove the device/codec, refuse D3 or firmware-active admission,
prevent DMA progress, refuse DSP halt/bus-master disable/configuration restore
or engine stop, and stick interrupt status. Unproved release retains DMA
claims, pins and allocations. Cold reset exists only in the fixture.
Firmware reads and deferred-work coalescing/cancellation are also exercised.

| Command | Result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/audio/run.sh --emu10k1` | PASS: focused model and integrated production fixture; final model coverage also runs in the full suite |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/audio/run.sh` | PASS: 20/20 groups; 1,045 EMU checks, 16,086,097 production-fixture checks |
| `nice -n 19 python3 scripts/hwledger.py generate` / `check` | PASS: 94 families, 658 IDs, 8 host evidence records; new 0006 and implemented 0008 |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.test_hwledger` | PASS: 14 tests; ingest fixtures isolated from recorded repository evidence |

The eight records cover modeled playback/capture for the four PCI device IDs,
at the host tier only. Family implementation tiers and field qualification
remain separate. Ledger tests now check that fresh generation invents no
evidence and regeneration preserves recorded evidence.

Ancillary credits/display-name and release-inventory checks still fail on
pre-existing omissions and unchanged hardware-report strings. The release
inventory also sees the new, deliberately unstaged source import as untracked.
The lane report lists the precise failures and compares them with HEAD.

The owner authorized disabling LeakSanitizer only for sandbox executions.
AddressSanitizer and UndefinedBehaviorSanitizer remain active. LeakSanitizer
and the i386 H1 adapter require a lead rerun outside the sandbox. No QEMU,
systemd scope, canonical image build, index/history change or diary edit was
performed. The full command/result table and exact lead reruns are in
`build/codex/audioemu10k1-report.md`.

## Qualification still required

Host models establish register/DMA/lifetime behaviour, not electrical routing
or audibility. A real board or tester log must confirm analogue output and
capture, notebook DAC/ADC wiring, shared INTx routing, actual DSP/P16V cadence,
and suspend/resume. Professional FPGA/dock initialization needs its own board
and the externally installed firmware. QEMU has no model of these controllers;
an integration smoke can prove only boot with the driver linked. All ledger
entries remain implemented; none is represented as hardware-qualified.

## Round 2 completion

Every upstream driver C file is now compiled exactly once: 17 in the directory,
plus `sound/synth/util_mem.c`, and four native platform units (22 objects).
The build recipe is shared by the image builder and host runner. A source
oracle checks complete/unique compilation coverage and all 36 pristine inputs
against the manifest, original Git blob identities and deterministic archive.
The archive SHA-256 is
`e8a9d937f977dc8d364f626d1b57593b5c9374707f81bc68fba23e036777cdcf`.

The target gate in the final full audio run passes the 4 KiB frame limit,
176 private globals, no collisions against 36 other available objects/libraries,
resolved internal references and an explicit allowlist of 55 native imports.
There is no xddx/DRM or other graphics-lane interface requirement. This is an
object/symbol gate and host fixture link, not a full VMM link or image build.

Optional proc and synth units use context-owned private registration records.
Tests execute bounded diagnostic text, truncation canaries, binary DSP readback
and disassembly; signed-16 and unsigned-8 sample transfer; mapped hardware voice
prepare/trigger/update/release/terminate/free; synth removal and re-registration;
allocation refusal; DMA retirement with pins retained until the global stop
proof; and active capture across native suspend/resume on all seven chip paths.
Generic ALSA event dispatch, SoundFont parsing and Linux endpoints are not native
APIs. Native MIDI and DOS VM rendering retain their existing service paths.

Executing these previously omitted paths found upstream signed-shift UB in the
proc channel masks, synth routing nibble and synth cache-size field. Separate,
reproducible unsigned-shift build copies preserve the hardware words, alongside
the earlier PCM attenuation patch. Pristine sources remain unchanged; neither
ASan nor UBSan is suppressed. `PATCHES.md` lists every substitution.

Final round: focused model PASS; full audio 20/20 groups PASS; ledger tests 14/14
PASS; ledger generation/check PASS with all eight records retained at host tier;
36 source files plus archive hashes PASS. No public SDK/ABI header changed.
LeakSanitizer, H1, canonical integration and real-board evidence remain lead-only,
with the exact external commands recorded in the lane report.
