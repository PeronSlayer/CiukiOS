# fx-acc18: DOS acceptance investigation

Research checked after `date -Is`: 2026-11-04T14:58:06+01:00.
This is host analysis of supplied beta-img18 evidence, not a runtime pass.

## Sources and implementation decisions

- [Creative Sound Blaster Hardware Programming Guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
  ADPCM DMA and commands 16h/17h, 74h–77h, 1Fh/7Dh/7Fh: byte-counted
  transfers, three compressed formats, reference and continuation blocks.
  [Original DSP 2.02 firmware disassembly](https://github.com/schlae/sb-firmware/blob/a45580807f0aaec4469977e6b8a9d32f060319c9/sbv202.asm),
  `adpcm_2_decode`, `adpcm_4_decode`, `adpcm_2_6_decode`, supplies the
  predictor, adaptive step, saturation and special final 2.6-bit code.
  [RigelEngine's decoder](https://github.com/lethal-guitar/RigelEngine/blob/30afeff8f0b105eac77ee0a2fbd54b06e1a49b60/src/assets/voc_decoder.cpp)
  independently follows that firmware. Repository `dosvm_sb16.c` instead
  emits zeros for every ADPCM byte. Implement all three formats on the
  existing per-VM DMA/PCM path, including reference/continuation lifetime;
  do not lower the delivered-audio gate or alter the title's sound settings.
- [DPMI 0.9 specification, section 6](https://www.phatcode.net/res/262/files/dpmi09.html):
  AH=4Ch terminates a protected-mode client; AL is its application return
  code. Host identity does not depend on AL being zero. The existing
  `client_evidence` incorrectly requires `code=00`. Accept internally
  consistent termination records, retain their codes for review, and keep
  gameplay, normal program return and successful cleanup independently
  required. A malformed AX/code pair must not establish host use.
- [HP Technical Reference 361834-001](https://h10032.www1.hp.com/ctg/Manual/c00236571.pdf),
  C.2 and 5.6, and [DOSBox Staging keyboard source](https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/main/src/hardware/input/keyboard.cpp):
  make/break ordering and typematic are separate. The existing fx-wackyesc
  analysis establishes Wacky's sampled last-scan overwrite. Its bounded
  200 ms guest-time policy and regression were not integrated in img18
  (`DOSVM_KBD_HOLD_US` is still 120000). Apply that general policy, retaining
  the existing focus, FIFO, BIOS-only, no-repeat and cancellation rules.
  This does not establish a measured bound for every game frame.
- Windows 98 Resource Kit, read-only local
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm`, Virtual
  Machine Manager and Memory Paging: independent DOS VMs and demand paging.
  No VM memory limits, commitment policy or NT NTVDM assumptions change.

## Evidence before implementation

The supplied failures ran image
`02312b0ed1aeaad0738c95d1bb639b10e6a6727ae9f846dfd7bdfc157272208a`.
The local promoted records in the beta-img18 worktree are gameplay
**explorations**. `dos_gameplay.recipe` removes `dos_game`, so their finish
does not run delivered-audio or DPMI-host checks. Rebinding a screenshot
does not qualify those new checks.

- Wacky, `e40ab8fd`: gameplay and delivered audio pass; the final screen is
  the in-race menu. All quit keys reached the keyboard, with paced breaks
  and no dropped bytes; the VM never reports program return. The promoted
  run `13e3eb93` returned using the same quit sequence. This is consistent
  with the already documented intermittent sampled-input defect, not an
  established new img18 code regression. Runtime replay remains necessary.
- Duke II, `136f2463`: PCM energy and nonzero counts stay exactly zero,
  while OPL and sink advance. The promoted `06253ea6` checkpoint log also
  has zero PCM energy. The installed `NUKEM2.CMP` has SHA-256
  `3083e92df83476eab94b496f2561fbf3d1e057fddd127cd072ca0a10a8aa4431`;
  its `SB_*.MNI` VOC headers contain codecs 1, 2 and 3 (4, 2.6 and 2 bits),
  as well as uncompressed PCM. The long-standing silence placeholder is
  a product defect exposed by the new evidence gate.
- Terminal, `7fbb5cff`: gameplay, delivered audio, program return and
  cleanup pass. Line 3493 records client 1 terminating in protected mode
  through INT 21h, AX=4C28h, code 28h, depth 0. The gate rejects only that
  nonzero code. The earlier promoted `dacf68fa` log already contains the
  same failed 0501h request (01621000h); it does not establish an img18
  allocator regression. Handled #DE records and an advisory allocation
  refusal are retained as separate observations, not proof of host absence.

Verification, class audit and integration frontier are completed below.

## Inspection bisect

- `397082ce4` introduced the ADPCM silence placeholder. It survives unchanged
  through the img18 integrations; `66f8f2501` adds the delivered-audio gate
  that exposes it. fx-os-devices2 does not explain PCM silence in the older
  promoted log. fx-dosproof3 changes the publication transport, not decoding.
- `66f8f2501` also introduced the host-evidence `code=00` restriction.
  The calibration path never exercised it. The fix checks the producer's
  INT 20h / INT 21h AH=00h/4Ch semantics, including AX/AL consistency,
  and exposes `exit_codes` alongside `exit_lines`.
- `416d53c0e` installed the 120 ms keyboard floor. The separate unintegrated
  fx-wackyesc worktree already contains the 200 ms fix and sampler test;
  those are carried forward here. The failed img18 log cannot identify
  the exact race sample at which a quit key was missed, so attributing
  this intermittent defect to a particular img18 merge would be unjustified.

## Class audit

The input audit from fx-wackyesc was checked against the installed manifest
and carried forward with its limits. Wacky's IRQ handler reads 60h at file
offset 7E588h, saves the original make **or break** to [28CD0h] at 7E629h,
and its race checks that byte at 6D114h/6ECC6h once per loop. A complete
make/break pair between samples loses the press at the application layer.
All six production IRQ routes are covered by the regression; the
160/180 ms polling intervals are stress parameters, not measured frame times.

| Other title | Previously inspected input path; exposure |
| --- | --- |
| DOOM | IRQ1 raw-scan ring; downstream key-state sampling remains exposed |
| Quake | `TrapKey` raw-scan ring; downstream state sampling remains exposed |
| Wolfenstein 3D | Per-key table plus make-only latch; table users exposed |
| Rise of the Triad | Per-key table plus scan ring; table users exposed |
| Commander Keen 4 | Per-key table plus make-only latch; table users exposed |
| Duke Nukem 3D | E0/make/break table and last-make latch; state users exposed |
| Heretic | IRQ1 scan ring; downstream state sampling remains exposed |
| Hexen | IRQ1 scan ring; downstream state sampling remains exposed |
| Descent | Per-key state, transition counters and event buffer; state users exposed |
| Descent II | Per-key state, down counts and make buffer; state users exposed |
| Shadow Warrior | Decoded per-key table and make latch; state users exposed |
| Cosmo | Per-key table and raw 60h polling; both exposed |
| Duke Nukem II | IRQ1 per-key byte table; state users exposed |
| Raptor | Per-key table and make latch; existing fx-keyhold regression |
| Hocus Pocus | Raw last-scan byte and configured control flags; exposed |
| Bio Menace | Per-key table and make-only latch; table users exposed |
| Blake Stone | Per-key table and make-only latch; table users exposed |
| Terminal Velocity | GAME.EXE table and chained handler; state users exposed |
| Jazz Jackrabbit | RTM per-key table and make latch; state users exposed |

The audio audit covers all nine compressed playback commands, rather than
special-casing Duke's filename or codec. Regression vectors distinguish
the final 2.6-bit sign/magnitude pair from the different DOSBox table
interpretation. Tests cover all formats' reference/continuation behavior,
one-byte blocks, pause/resume, auto-init continuation and boundary exit,
plus sustained delivery through the production PCM mixer and sink.
Existing tests retain PCM, DMA fault/masking, stereo, queue limits, IRQs,
direct DAC, OPL and lifecycle checks. No compressed game assets are added.

The host-evidence audit applies to every title declaring an extender in
`games20.json`, and retains the existing original DOOM/Quake certificate
and wrong-VM/client/generation/hash negative controls. It does not treat
an allocation refusal or a guest-handled exception as proof of host absence.
Terminal's allocation refusal and four handled divide exceptions remain
observations for original-title review; neither is silently removed.

## Host verification and frontier

### P2 follow-up: sample deadlines and partial packed bytes

The lead's `build/lead-scratch/fx-acc18-review-1536.md` identifies delayed
publication and timestamps falling inside a pause. Rechecked the
[Creative guide, D0h/D4h, pages 6-24 and 6-26](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf)
and the [DSP firmware timer vectors](https://github.com/schlae/sb-firmware/blob/master/sbv202.asm):
`vector_dma_dac_adpcm2`, `vector_dma_dac_adpcm4` and
`vector_dma_dac_adpcm2_6` retain the packed data in r6 and its remaining
sample count in r3, decoding one code per timer interrupt. The pinned
revision URL was unavailable on this follow-up; the upstream master file
was readable. No firmware code is copied or vendored.

Decision: clock ADPCM at decoded-sample deadlines, retain the packed byte
and undecoded count per VM, and preserve these, predictor, adaptive step
and fractional sample phase across D0h/D4h. Read DMA only when a new byte
is needed; complete a block after its final decoded sample. Reset or
replacement invalidates pending codes. Eliminate timestamp backdating.
Regressions must check pre-pause PCM, resumed deadlines, predictor and DMA
state for all formats and reference, continuation and auto-init commands.

The pre-fix code fails the new pre-pause PCM count assertion. The completed
fixture passes 108 partial-byte pause cases across every packed-code split
and all three bytes, with sample-aligned and fractional pauses. It includes
the review's exact 2-bit/8 kHz/1 ms replay. Predictor, adaptive step, DMA
position/count, resumed segment timestamps and final IRQ boundaries match
the expected stream. Cached codes play with DMA masked and their source
byte overwritten; reset/replacement drop pending codes. All three sustained
production-mixer checks still deliver 1,024,000 PCM/sink frames per format.
The main DOS VM fixture completes 173,724,395 checks. Its full runner has
20 groups: 13 pass and seven fail only at LSan's sandbox-blocked thread
scan. No functional assertion or ASan/UBSan memory diagnostic appears;
no green sanitizer result is claimed. All three affected kernel units
also compile with canonical i686 flags and the 4096-byte frame bound.

The following bullets record the initial implementation, before the P2
follow-up above. Commands ran one at a time with `nice -n 19`, leaving repository sanitizer
and leak-detection settings intact. Exact commands, intermediate fixture
corrections and results are in `build/codex/fx-acc18-report.md`.

- The new keyboard model fails with the old 120 ms hold (160 ms polling,
  phase 120 ms) and passes all 4080 phase cases with 200 ms. Existing
  keyboard checks complete 3,555,376 assertions.
- The ADPCM regression fails before decoding/reference timing is added.
  Final known-answer, reference-only, continuation, pause/resume, queued
  reference replacement, auto-init/boundary exit and partial-reset checks
  pass for all three formats. Each format separately delivers 1,024,000
  non-silent PCM and sink frames through the production mixer, meeting
  the existing stereo energy, duration and starvation/FIFO/halt bounds.
- The final complete DOS VM default fixture finishes 173,414,121 checks.
  Its command has 20 groups: 13 pass and seven fail at the sandbox's
  LeakSanitizer thread scan. The final focused ADPCM and existing audio
  suites likewise finish their assertions and fail at LSan completion.
  These are not green sanitizer results.
- `test_dosproof.py` passes all 14 tests; `test_dos_games20.py` passes all
  29. `test_acceptance.py` runs 91: 87 pass, one skips, and three are
  blocked by LSan or denied localhost sockets. No actual QEMU is started.
- The SB16, keyboard and containing DOS VM units compile with canonical
  i686 flags, `-Werror` and the 4096-byte frame bound. Shell syntax and
  `git diff --check` pass. No public ABI/SDK records or constants changed.

The lead still needs capable-host sanitizer/socket checks, review and
integration, a canonical build, refreshed calibration image provenance,
and serial `acc-dos-wacky`, `acc-dos-duke2` and `acc-dos-terminal` runs.
Repeated Wacky replay must qualify the intermittent path; the modeled
phase sweep does not establish the actual race-loop period. No QEMU,
hardware or new-image acceptance success is claimed here.
