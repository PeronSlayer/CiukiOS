# Duke3D playback startup and virtual audio lifetime

Directive: [fx-duke3daudio](../directives/fx-duke3daudio.md).

## Primary sources and implementation decision

The directive's upstream URL is misspelled: the preserved release is
[videogamepreservation/dukenukem3d](https://github.com/videogamepreservation/dukenukem3d).
[BLASTER.C](https://github.com/videogamepreservation/dukenukem3d/blob/master/audiolib/SOURCE/BLASTER.C),
`BLASTER_BeginBufferedPlayback` and `BLASTER_DSP4xx_BeginPlayback`, program
auto-init DMA, the rate, callback, PIC mask and DSP transfer in that order.
The SB16 path uses DMA5 for 16-bit samples; the block length counts words.
[MULTIVOC.C](https://github.com/videogamepreservation/dukenukem3d/blob/master/audiolib/SOURCE/MULTIVOC.C),
`MV_StartPlayback` and `MV_TestPlayback`, wait two seconds for the callback
to change the mix page. On failure, DMA position distinguishes a stalled
transfer from a missing IRQ callback. A queued/rendered PCM block alone
cannot qualify startup.

[Creative's Hardware Programming Guide](https://www.phatcode.net/res/243/files/sbhwpg.pdf),
DSP reset, DMA playback and commands D0h/D4h/D5h/D6h, distinguishes resetting
device state from pausing transfers. Host VM suspension must retain the
guest's own pause bit, partial command, DMA counter, pending interrupt and
auto-init state. It must not send a guest DSP reset or acknowledge an IRQ.

Microsoft's *Windows 98 Resource Kit*, owner's read-only
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_3.htm`,
`wrkc28_4.htm`, `wrkc25_1.htm` and `wrkc12_1.htm`, describes resource
virtualization for DOS VMs, including timers, sound and emulated legacy
audio. The [Microsoft VxD lifecycle contract](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
17.4.2, makes a suspended VM non-runnable until resume and requires restoring
device focus state. These are V86/VxD semantics, not NT NTVDM. These sources
establish the lifecycle model; they do not document every Windows 98 VSBD
or VDMAD implementation detail.

Repository comparison: `dosvm_audio_suspend` already retains DSP/DMA/PIC
state and silences the output consumer. However, `dosvm_fullscreen_checkpoint`
rebases PIT/OPL on resume without retiring the unserviced portion of
`v->ticks`. If the VM clock worker has not run during the park, the next
`dosvm_clock_turn` advances DSP/DMA by parked wall time. Rebase that clock at
the resume boundary too, preserving BIOS wall time and park accounting.

The new reset at every successful outer observed EXEC return gives a stack
observer destructive device-lifetime authority. An EXEC return can be an
intermediate batch line, launcher or extender cleanup continuation. Defer
reset until the shell actually requests keyboard/input-idle service, with
no EXEC, overflow or DPMI client remaining and the recorded parent PSP
selected again in the validated DFV2 SDA field. A subsequent EXEC retains the
devices until the whole chain finishes. No new ABI, guest patch, title-specific
device behavior, memory limit, DMA addressing rule or panic path is needed.

## Causality boundary

The supplied T23 excerpt shows a mode-3 fullscreen park around tick 42794,
fullscreen entered at 43386, a return transaction at 45064, then the first
reported DMA5 start around tick 47217 and DPMI exit 4C01h at 49409.
The two-second post-start interval matches ASS's callback timeout. It does
not prove that the earlier park overlapped playback. Discovery records are
deferred, so their emission time is not the exact port-write time.
`reason=dma refused=45` is a count of declined **lean trap shortcuts** while
DMA pins need settling; the ordinary trap tail settles them. It is not a
DMA controller refusal and cannot itself identify the playback failure.

The host regressions establish the lifecycle defects and their consequences.
The supplied log has no reset/suspend or first-IRQ state sufficient to prove
which defect caused this particular hardware failure. The lead must retain
that distinction when qualifying the fix.

The new bounded `lifecycle=retire|suspend|resume|first-irq|irq-enter` records
include the event tick, generation, DSP active/pause/cause bits and DMA
channel/mask/address/count. They retain one event of each kind on an ordinary
boot (four in verbose mode), through the existing bounded diagnostic queue;
they never format or write serial output in a port, park or IRQ path. A
`retire` snapshot is taken before reset. Compare event ticks, rather than
serial emission order; missing records in a full queue are not proof that
an event did not occur.

Host coverage comprises 64 device/park replays, 16 real production DPMI IRQ
delivery/ACK/EOI/IRQRET replays (16- and 32-bit clients), and a shell chain
replay with failed/nested EXECs, parent-PSP checks and final input retirement.
The non-trapping callback increment in the DPMI fixture is synthetic; it is
not execution of the original ASS library or the original game.
Restoring each old mechanism separately in a preprocessed host fixture
fails its corresponding regression: parked time changes the frozen audio
clock; immediate outer-EXEC reset destroys the retained batch-chain state.
Both negative controls retain sanitizer and leak detection. The positive
fixture completes 245,917 assertions, but the sandbox prevents LeakSanitizer
shutdown and the baseline VME fixture has a separate compile conflict; see
the implementer report for exact commands and results. Four changed i686
production translation units also compile with the canonical 4 KiB frame
warning limit. These are host/object checks, not a qualified hardware image.

## Lead acceptance and calibration recipe

Use one canonical image, its SHA-256, and the owner's original installer and
sound setup. Keep the standard `acc-dos-duke3d` gate, but also exercise the
desktop launch batch (including its sound setup/launcher EXECs), starting
in fullscreen **text mode**, as in the T23 excerpt. The existing acceptance's
fullscreen-request match accepts any mode and does not require a park at a
particular point in audio initialization. Its passing switch therefore does
not establish coverage of that startup boundary. The installed calibration
fixture `build/downloads/dos-titles/duke3d-installed/DUKE3D.CFG` has
`NumChannels = 2`, **`NumBits = 8`**. The acceptance's `digital` step accepts
either `play_dma=1` or `play_dma=5`, rather than requiring both. The supplied
T23 log uses **DMA5**, the 16-bit path: a passing calibrated 8-bit QEMU run
does not qualify the owner's 16-bit configuration. QEMU's brief video switch
also does not force the unserviced firmware interval.

Run SB16 8-bit/DMA1 and 16-bit/DMA5, mono and stereo, 22000/22050 Hz; confirm
the setup configuration saved each choice. Include auto-init playback and
the setup's single-cycle effect test. Arrange a display switch after DMA
programming and before the first block IRQ, and another with that IRQ pending.
The host regression additionally models a 600 ms firmware interval with no
VM-clock turn, which a quick QEMU video transition need not produce.

For each row, retain first DMA/DSP start, DMA position, first IRQ cause,
PIC IRR/ISR/IMR and first guest callback evidence, plus cadence/output
records. Require a changed mix page within ASS's two-second check, advancing
DMA and IRQ service, at least the existing 20-second qualified sink/PCM
observation, successful natural quit and final silence. Returning from a
setup or launcher must not reset the parent; returning to the final prompt
or Finished window must stop stale auto-init/OPL/MIDI sound. Suspend/resume
must be silent while parked and resume the retained transfer and pending IRQ
without a guest reset, catch-up burst or manufactured acknowledgement.

Do not promote a new calibration JSON or claim a QEMU/T23 pass from host
replays. The lead records actual run identity and image-bound evidence.
