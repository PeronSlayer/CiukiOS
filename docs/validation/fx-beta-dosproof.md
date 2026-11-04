# DOS extender and delivered-audio acceptance

Directive: [fx-beta-dosproof](../directives/fx-beta-dosproof.md).
Implementation and host observations: 2026-11-03. Runtime acceptance remains
with the lead. No canonical image, QEMU or hardware run was performed here.

## Research and decisions

The actual implementation was compared with these primary documents before
changing it:

- [DPMI Committee specification 0.9](https://github.com/OpenRakis/Spice86/wiki/DPMI-0.9-Specs),
  functions 0202/0203, 0301/0303/0304, 0501/0502 and 0600/0601. The independent
  LE client handles a real invalid-opcode exception, adjusts its saved return
  IP, executes a real-mode callback with the documented return structure,
  locks two untouched pages across an unaligned boundary twice, balances the
  locks, and releases its memory. It also exercises DOS file read/write/delete
  and VBE 4F00/4F01/4F02/4F05, including a colored mode 101h aperture
  pattern, before returning to text. The runtime recipe uses `--hold` for a
  bounded 20-second display dwell per extender. The shared selector from
  DPMI 0002h belongs to the host and is left for client teardown.
- [Original PMODE/W 1.33 manual, preserved with its source](https://github.com/amindlost/pmodew/blob/main/docs/pmodew.doc),
  sections 1.2–1.5, also checked against `/opt/watcom/binw/pmodew.doc`.
  PMODE/W is an embedded LE stub and uses the existing DPMI host when present.
  The test checks the pinned original MZ load module byte for byte inside the
  linked executable, accounting for the linker's enlarged MZ header.
- [Open Watcom linker system definitions](https://github.com/open-watcom/open-watcom-v2/blob/master/bld/wl/lnk/specs.sp)
  specify the `dos4g` and `pmodew` LE systems. Two independently linked copies
  of the same probe exercise their respective unmodified runtimes. Both the
  standalone runtimes and final executable digests are mandatory pins.
- [CWSDPMI upstream](https://sandmann.dotster.com/cwsdpmi/) was attempted but
  inaccessible from this sandbox/browser. Sandmann's
  [preserved original documentation](https://github.com/TritonDataCenter/sdcboot/blob/master/freedos/doc/cwsdpmi/cwsdpmi.doc)
  distinguishes a provider from a program using an existing Windows DPMI
  host. That preserved manual is r7, **not** provenance for the r1 binary.
  The actual Quake shareware binary identifies itself as `V0.90+ (r1)`;
  its exact 25,920 bytes are pinned separately. Executing it and returning
  under an existing host demonstrates coexistence only. It does not prove
  execution of its protected-mode provider. The lead's follow-up accepts
  `cwsdpmi-existing-host`: the pinned Quake DJGPP client uses the VMM host,
  with its original CWSDPMI stub present. No provider requirement remains.
- **Windows 98 decision:** Microsoft's [KB Q121962, Windows Supports DPMI
  Specification Level 0.9 Only](https://helparchive.huntertur.net/document/106868)
  (preserved Microsoft article, explicitly applies to Windows 98) states that
  Windows starts a DPMI server when loaded and applications use that existing
  server. This directly supports the lead's existing-host policy.
  The owner's Windows 98 Resource Kit, chapter 28,
  “Virtual Machine Manager” and “Application Support” (local read-only
  `build/rskt/wrkc28_4.htm` and `wrkc28_10.htm` in the lead's tree), describes
  the VMM-managed DOS session. It does not explicitly document DJGPP's stub.
  DJGPP's own [startup description](https://www.delorie.com/djgpp/doc/eli-m17n99.html#Extending%20DOS)
  specifies detecting an existing Windows DPMI server before loading CWSDPMI;
  its [Windows 9X allocation documentation](https://www.delorie.com/djgpp/v2faq/faq15_1.html)
  identifies the DOS Box's DPMI host memory settings. Together these support
  the lead's Windows 98 DOS-box policy. PMODE/W 1.33 manual sections 1.4–1.5
  likewise assign DPMI functions to the existing host. The supplemental
  PMODE/W fixture therefore exercises that client path, not a second host.
- Creative's [Sound Blaster Series Hardware Programming Guide](https://www.phatcode.net/res/243/files/sbhwpg.pdf),
  DSP transfer and CT1745 mixer sections: guest DMA progress and source volume
  are separate observations. No guest DSP semantics or speaker command policy
  was changed. A continuing DMA transfer cannot certify final output.
- Yamaha's [YMF262 reference](https://ardent-tool.com/datasheets/Yamaha_YMF262.pdf)
  and [November 1994 datasheet](https://bitsavers.trailing-edge.com/components/yamaha/YMF262_199411.pdf):
  the OPL family supports independent output routing. Channel energy must be
  tested independently; a key-on count alone is insufficient. Existing
  production synthesis/routing is retained and exercised through the mixer.
- Intel [ICH3-M 290716-001](https://datasheet.lcsc.com/datasheet/pdf/7d520883a0f21f1845e4892c5243848a.pdf?productCode=C3247608),
  PCM-out status register/FIFO-error description, and
  [AC'97 revision 2.3](https://hands.com/~lkcl/ac97_r23.pdf), section 5.5:
  completed buffer programming and digital sample production do not certify
  analog output. FIFO errors, halt deltas and missing sink energy fail the
  measured gameplay interval independently.
- Cirrus [CS4297A DS318](https://statics.cirrus.com/pubs/proDatasheet/CS4297A_PP6.pdf),
  sections 4.2 and 4.10: master and PCM attenuation/mute remain downstream of
  the digital mixer. Physical listening is therefore a separate requirement.
- [QEMU v9.2 WAV backend source](https://github.com/qemu/qemu/blob/v9.2.0/audio/wavaudio.c):
  it writes a fixed PCM WAV header and sample stream. Its final header seeks
  cannot work on a FIFO; the collector validates the original header and
  intentionally needs no final lengths. Teardown may print a WAV header-seek
  diagnostic. No PCM file or waveform hash is retained.

This follows Windows 95/98 DOS sessions using the VMM's DPMI service; no NTVDM
assumption or change to the host's advertised memory is involved.

## Extender matrix

`tests/dos-titles/extenders.json` is the acceptance contract. It names DOS/4GW
1.97, PMODE/W 1.33, Doom's embedded DOS/4GW Professional 1.95 and the CWSDPMI r1
delivered with the selected Quake edition. The lead confirmed using the exact
builds the pinned shareware titles carry; PMODE/W 1.33 is supplemental because
none of these twenty editions carries PMODE/W. The Watcom DOS/4GW 1.97 probe
is distinct from the bound Professional builds in the original titles.

The catalog now calls Quake's client `djgpp` and Jazz's client `borland-rtm`.
Quake's installed metadata explicitly describes its native-host use and
fallback. Jazz's executable contains `rtm.000`, `dpmi.000` and Borland copyright
identifiers; its RTM.000 explicitly identifies RTM loader 1.1. DPMI.000's
release is pinned by digest, without inventing a numeric version. Neither
title is treated as proof that a CWSDPMI provider ran.

Every `games20.json` coverage entry records an `extender_version` and
`extender_evidence`: archive name/digest, executable/runtime file sizes and
digests, and literal version identifiers at measured byte offsets. Staging
checks these against the already verified installed payload and archive pin;
DOS/4GW version labels must match the actual embedded banner. Independent
extraction matched all recorded runtime files for eighteen archives. Descent
and Descent II use the existing lead-pinned installed files and original
archive pins; their segmented SOW installers have no independent extractor.

| Title ID | Extender/build in the pinned edition |
| --- | --- |
| doom | Embedded DOS/4GW Professional 1.95 |
| quake | DJGPP go32stub 2.00T, CWSDPMI V0.90+ r1 fallback present; VMM host |
| wolf3d | None; real-mode DOS |
| rott | Embedded DOS/4GW Professional 1.97 |
| keen4 | None; real-mode DOS |
| duke3d | Embedded DOS/4GW Professional 1.97 |
| heretic | Embedded DOS/4GW Professional 1.97 |
| hexen | Embedded DOS/4GW Professional 1.97 |
| descent | Embedded DOS/4GW Professional 1.97 |
| descent2 | Embedded DOS/4GW Professional 1.97 |
| shadowwarrior | Embedded DOS/4GW Professional 1.97 |
| wacky | Embedded DOS/4GW Professional 1.97 (corrected from `none`) |
| cosmo | None; real-mode DOS |
| duke2 | None; real-mode DOS |
| raptor | Embedded DOS/4GW Professional 1.97 |
| hocus | None; real-mode DOS |
| biomenace | None; real-mode DOS |
| blakestone | None; real-mode DOS |
| terminal | Embedded DOS/4GW Professional 1.97 in GAME.EXE, launched by TV.EXE |
| jazz | Borland RTM loader 1.1 plus exact pinned DPMI.000 (286) |

`acc-dos-extenders` stages independent fixtures in a private run overlay,
launches them through the desktop DOS Box, requires both measured PASS records
from the same VM generation, two mode-101h fullscreen entries with retained
screendumps and a clean natural return, and binds its coverage
certificates to the staged file hashes and matrix digest. It does not modify
the canonical DOS base. The runner never downloads or silently repins media.
A partial, pending, duplicate, stale-image or wrong-pin matrix cannot produce
an ACCEPTED `acc-t23` candidate verdict. Existing pending-case behavior remains
for other trial items; it cannot waive this matrix.

`acc-dos-doom` provides the 1.95 original-edition certificate and
`acc-dos-quake` provides `cwsdpmi-existing-host`. Both require verified staged
hashes, the matrix digest, a successful nonzero-client `[dpmi] exit` record
from the current launch-to-return interval, a verified C: tree and clean
teardown. Existing generation captures bind the record interval even though
the DPMI exit line itself has no generation field. Quake's CWSDPMI.EXE must
remain present and match its exact pin. The standalone CWSDPMI replay is
only a diagnostic; it cannot produce this certificate. Exception, nested
lock, callback and VESA 101h obligations remain with the independent
DOS/4GW/PMODE/W fixtures; they are not inferred from Quake gameplay.

## Audio evidence and bounds

### Serial backpressure follow-up (2026-11-04)

The review of fx-dosproof2 found that ordinary `klog` waits for protected
UART capacity from a running task. Its timeout retries do not bound the total
wait. That path cannot belong to `vm-clock`, which also advances PIT/DSP
devices. TI's [TL16C550C register and interrupt descriptions](https://www.ti.com/lit/ds/symlink/tl16c550c.pdf)
distinguish transmitter readiness from software admission; readiness has no
maximum latency that could bound such a wait. The existing transmitter owns
all normal UART I/O in its interrupt handler.

Keep the clock's publication work to a due check and counter copy into one
fixed mailbox per slot, then a bounded enqueue to the existing `device-work`
worker. Never overwrite a queued mailbox. A full work ring leaves the sample
due for retry and increments the existing `kwork_stats.lost` counter. The
worker copies the mailbox before releasing it and emits through
`klog_periodic`, yielding between the three paths. This path never reserves
protected UART space or waits for readiness: whole rejected records increment
`serial_stats.periodic_dropped` and `dropped`. Retain the existing disk ring
and black-box capture even when UART admission fails. Reject queued snapshots
after detach/revoke/reuse by the slot epoch. No task or public ABI is added.

This is a scheduling/logging fix, not a change to Creative DSP acknowledgement,
Yamaha output routing, Intel FIFO-error semantics or Cirrus analog mute. The
primary references above were rechecked. Missing/stalled publication still
fails acceptance; a dropped record cannot count as delivered-audio evidence.

`nice -n 19 bash tests/host/dos/run_dosproof_serial.sh` exercises the real
clock service, publisher, work ring, logger, wait queues and transmitter.
Six 5,000-tick runs cover full/stalled, full/slow-draining and empty/stalled
16450/16550 UARTs. Each slot completes 5,000 modeled device ticks and 240,000
DSP frames, with no UART wait or producer port access. Each full run counts
all 60 rejected records. A seventh scenario covers full work admission,
retry, delayed consumption and epoch reuse. Device-turn boundaries and
CPU/UART/scheduler transport are modeled; real PIT/SB/DMA/mixer behavior
remains in the companion `run_dosproof_audio.sh` replay. Replacing the
publisher with committed fx-dosproof2 code trips the UART-wait guard at its
first due sample. All new assertions print PASS, then LeakSanitizer exits 1
because this sandbox denies its thread inspection. This is not a green
sanitized qualification; leak detection remains enabled.

### Image 17 follow-up (2026-11-04)

Image `93a3ec4d` delivered audible-energy samples but emitted no `[dos-output]`
records: `dosvm_audio_record` runs with physical IF clear in monitor/device
contexts. Its conditional logger therefore never ran. Publication snapshots
now belong to the existing IF-enabled `vm-clock` task after its device turns,
independent of DSP records or guest IRQ nesting. IRQ/trap recording only queues
its existing bounded diagnostics. Each attached slot retains its coherent
three-path snapshot and one-second logging limit; the refill worker still
does no output-evidence formatting. No thread or public ABI is added.

The image 17 DOOM play step ran for 34.071 host seconds but its WAV FIFO
contained only 735,232 frames (15.317 seconds at 48 kHz). The recipe's
30-second sleep measures host time, not delivered frames. QEMU's original
[WAV backend](https://github.com/qemu/qemu/blob/v7.2.0/audio/wavaudio.c)
rate-controls writes, and its
[audio timer and rate control](https://github.com/qemu/qemu/blob/v7.2.0/audio/audio.c)
use `QEMU_CLOCK_VIRTUAL`. Both `qemu-t23.json` and the supplied image 17 argv
select `-icount shift=1,sleep=on`: the virtual clock advances two nanoseconds
per executed guest instruction, with no promise of matching wall time during
busy gameplay (see QEMU's
[`-icount` manual](https://www.qemu.org/docs/master/system/invocation.html)).
Consequently host monotonic time cannot certify sample duration. This explains
why the wall-time recipe can end with a short sink capture; it does not
establish a transport defect from duration alone. Keep the qualified profile's
instruction-count clock settings intact.

Keep capture armed after the original play actions until the actual sink and
every required publication path span at least 20 seconds. Also require the
last snapshots within three host seconds of that gameplay endpoint. Bound
the entire play step to 180 host seconds, fail on expiry, and keep the existing
35-second storage cap, energy/channel/starvation/FIFO/halt verdicts. This
supplies a measured final gameplay snapshot even when guest programming stops
or QEMU falls behind wall time. It never counts menu or quit samples.
The publication baseline is the serial line count at play entry: screen-only
predecessors can leave the generic serial cursor pointing back into the menu.

Creative's DSP/mixer, Yamaha's routing, Intel's FIFO-error and Cirrus's analog
mute references above were rechecked: those device semantics and the physical
listening obligations remain unchanged. Host regressions must exercise the
production device-record path with physical IF clear, then the production
clock service with IF enabled, all slots, OPL-only/idle periods, rate limits,
and teardown/reuse. Runner controls must reproduce a 15.3-second capture after
the wall-time actions, continue to real sample/publication duration, and fail
short, stale or stalled evidence without reducing the 20-second threshold.

The previous `audio_vm_ring` tap runs inside `audio_mix`, before publication.
It remains diagnostic evidence. New per-VM counters advance only after a
successful backend publication; `-EAGAIN` retains one pending quantum without
counting it twice. They record total frames, per-channel nonzero frames and
sum-of-squares for the post-master digital sink, plus PCM/OPL component
projections after the logical master gain. The worker logs a coherent
snapshot at most once per second, outside guest IRQ chains and outside the
refill worker. OPL-only games are included.

Component values are gain-adjusted projections: they distinguish source
mute/drop/channel loss from unrelated native audio. They are not isolated
analog recordings, and cancellation or an error after the component tap can
still obscure attribution in a combined signal. Exact source-to-mixer sample
checks remain in the existing VM PCM and OPL host tests. Runtime listening
must additionally isolate the sources below; do not infer independent
physical-source audibility from a summed waveform alone.

Every DOS gameplay run now uses a QEMU PCM16 stereo WAV FIFO at 48 kHz. A
reader continuously drains it, discarding boot/menu/quit samples and retaining
only the `play` step, retaining its first 35 seconds at most and draining
later samples without storing them. Input actions can legitimately extend
the interval beyond 35 seconds (Shadow Warrior includes a documented pause);
the run deadline still rejects a hung step and publication/freshness checks
cover the complete step. The result records discarded frame counts.
The retained raw buffer is capped at 35 seconds / 6,720,000 bytes; analysis
briefly makes a second bounded sample copy. The
reader operates during blocking QMP commands, closes on teardown, and never
leaves a waveform dump. The result retains only one-second energy values.

During the existing 30-second play step the verdict requires:

- At least 20 seconds of publication progress in every required path and at
  least 20 seconds from the actual QEMU sink; no counter reset/rate change.
- Mean squared signal at least 16 on each channel. PCM/sink nonzero frames
  must cover at least 0.1% of the interval; OPL at least 10%. These are
  conservative acceptance thresholds, not perceptual loudness claims.
- For editions with music, sink energy in at least 75% of complete one-second
  windows; editions without bundled CD tracks retain effects-only checking.
- Source starvation at most 1% of delivered frames and zero FIFO/halt deltas.
  Existing programming, note and DMA cadence checks remain for diagnosis.

The lead accepted these thresholds and the two-channel default as initial policy;
intentional long musical rests or an intentionally one-sided edition must
receive a documented explicit policy, not a silent downgrade.

## Host observations

- New Python matrix/output controls include original-edition certificates and
  twenty runtime identities, with negative controls for provider relabeling,
  missing CWSDPMI bytes, wrong archive/version/offset/generation and teardown.
  The worktree report records the final rerun counts and exact exit status.
- Exact DOS/4GW and PMODE/W replay on the pinned FreeDOS reference: both
  clients print PASS; the real exception and callback counters increment,
  VBE calls succeed and clients terminate with zero remaining DPMI resources.
  CWSDPMI r1 executes and returns without entering a protected-mode client.
  All three subprocesses subsequently exit 1 because LeakSanitizer cannot
  inspect threads under this sandbox's ptrace restrictions. This is not a
  green sanitized replay, and the reference does not qualify the unified IFS.
- The current unified DOS guest cannot be built here: the pinned 32-bit
  Open Watcom `wmake` receives `Bad system call`. The existing qualification
  record is stale for this worktree and is not reused.
- Twelve sustained 21-second production SB/DMA/OPL/mixer sink scenarios print
  PASS, including native mixing contention, source/channel faults, sink
  silence/drop, FIFO/halt injection and teardown. LeakSanitizer then exits 1.
- Production `audio_service`/AC97 publication refusal/retry: 318 checks print
  PASS, including unchanged counters during two refused attempts and one
  commit of the retained quantum. LeakSanitizer then exits 1.
- Production DPMI PM16/PM32 conformance: 1,120,096 checks print PASS, including
  exception/callback/IRQ paths and 65,537 nested locks. LeakSanitizer exits 1.

The final worktree report contains exact commands and their exit results.
Sanitizer leak detection was not disabled for these new checks.

## Lead runtime commands

After integration, green host qualification and the canonical build, run one
QEMU at a time through the capped runner:

```sh
CIUKI_RUNNER_SLOTS=1 python3 scripts/test/run.py acc-t23 --image build/f0/ciukios.img --case acc-dos-extenders
CIUKI_RUNNER_SLOTS=1 python3 scripts/test/run.py acc-t23 --image build/f0/ciukios.img --case acc-dos-doom
CIUKI_RUNNER_SLOTS=1 python3 scripts/test/run.py acc-t23 --image build/f0/ciukios.img --case acc-dos-quake
CIUKI_RUNNER_SLOTS=1 python3 scripts/test/run.py acc-t23 --image build/f0/ciukios.img
```

Focused runs may pass their case while the candidate verdict remains INCOMPLETE
for missing matrix entries. On the full candidate, inspect per-game
`acceptance.dos_output`, its per-path counters and `waveform` energy windows,
`dos_extender_fixture`, `extender_coverage`, image SHA-256 and cleanup evidence.
Retain the compact results and serial capture. Do not replace the Quake
existing-host evidence with a standalone CWSDPMI invocation. The T23 must confirm the protected-mode VESA
behavior and analog paths on the same image hash.

## Physical listening checklist

Record image SHA-256, machine/codec, output jack/speakers/headphones, gain and
mute settings, edition pin, title, gameplay actions, listening interval and
listener. Test all twenty `games20.json` editions, not private commercial media.
For every title record PASS/FAIL/NOT RUN separately for each applicable row:

| Check | Required physical observation |
| --- | --- |
| Digital effects | Turn music down in the game's setup; sustain gameplay for at least 30 seconds with repeated effects. Hear the effects, with no stuck/repeated samples or unexplained gaps. |
| OPL music | Turn digital effects down; listen for at least 30 seconds of continuing music. Register activity is insufficient. |
| Digital/MIDI music | Use the edition's declared music route and a quiet menu or equivalent controlled phase; confirm music independently of an effect. Quake's shareware has no bundled CD music. |
| Channels | With stereo headphones or known stereo output, hear each channel. Use application/source pan controls where available; record intended mono duplication or deliberate pan. |
| Negative controls | Muting the selected source must remove only that source; restore it and hear it again. Muting the system master must silence both. |
| Contention | Play a native sound while the DOS source is active; confirm the DOS source continues and restores its level after the native sound ends. |
| Return/relaunch | Quit naturally, hear the tail end, confirm silence after drain, then relaunch and hear fresh output. No stale held note or PCM loop. |
| Transport | Match the interval to the serial publication counters; no new FIFO/halt or excessive starvation. Note audible clicks or latency separately. |

A digital PASS with failed or absent listening evidence remains physically
unqualified. The checklist supplies no pre-filled listening verdicts.
