# fx-rottirq: SB interrupt audit and reflected-loop evidence

## Primary sources and implementation comparison

The original [Apogee BLASTER.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/BLASTER.C)
uses DSP 41h followed by C6h, unsigned mono mode 00h and a count of
255 for a 256-byte SB16 block. Its IRQ handler reads mixer 82h, acknowledges
8-bit DMA at base+0Eh, advances the mix buffer, invokes the callback and
sends **non-specific** EOI 20h to the master for IRQ7. A slave EOI is used
only for IRQs above 7. This differs from the directive's specific-EOI
description; the probe covers both 20h and 67h.

[DMA.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/DMA.C)
programs an auto-initialized memory-to-device 8237 transfer, mode 59h for
channel 1, with address/page and count-minus-one. DSP blocks divide that
larger circular DMA allocation.

[MULTIVOC.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/MULTIVOC.C)
has two different waits: `MV_TestPlayback` explicitly enables interrupts
and polls `clock()` for two seconds, checking whether `MV_MixPage` moved;
`MV_VoicePlaying` queries the voice list, with each `MV_GetVoice` saving,
disabling and restoring FLAGS. The original
[INTERRUP.H](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/INTERRUP.H)
implements the latter with PUSHFD/POP EAX/CLI and PUSH EAX/POPFD.
[TASK_MAN.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/TASK_MAN.C)
hooks IRQ0 and chains the previous timer vector on a 65536-clock carry.
[IRQ.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/IRQ.C)
also provides real-mode callback and protected-mode vector installation.
These sources describe the released library, not an instruction trace of
the particular SNDSETUP executable.

The [Intel 8259A datasheet](https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8259A.pdf),
pp. 15–18, defines separate IMR, IRR and ISR state, specific EOI selecting
one ISR bit, and default/spurious IRQ7 without ISR7 set. Ciuki's
`dosvm_pic_register`, `dosvm_pic_pending` and `dosvm_pic_ack` already
implement these distinctions. `v86_irq_deliver` requires virtual IF and
an expired interrupt shadow before reflecting and acknowledging a request.
The VM completion guard keeps a further same-IRQ request in `irq.owed`
until IRET or its existing timeout, independently of PIC EOI.

The [Creative hardware guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
sections 2-4, 3-5 and 3-11, distinguishes the DSP acknowledgement from
PIC EOI and describes continued auto-init DMA. Ciuki's `sb_cause`,
`sb_ack` and `sb_boundary` keep that separation: a high DSP line merges
blocks; reading 22Eh clears the 8-bit cause; EOI clears PIC service state.
The [DOSBox PIC implementation](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/pic.cpp)
likewise retains requests through masking/service, and checks eligibility
again after EOI. Its
[Sound Blaster implementation](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/soundblaster.cpp)
acknowledges pending 8-bit DMA on a base+0Eh read. No upstream code is
copied into the implementation or probe.

The local Windows 98 Resource Kit, `build/rskt/wrkc12_1.htm` at the main
checkout, describes kernel-mode Sound Blaster Pro emulation for DOS games.
`wrkc28_4.htm` describes VMM resource virtualization. These are Windows 9x
DOS VM semantics, not the Windows NT NTVDM architecture.

## Probe and current evidence limit

`tests/host/dosvm_rottirq_test.inc` independently programs the above device
protocol through production code. It covers six V86/DPMI delivery paths,
SB16 and legacy DSP commands, auto-init and single-cycle DMA, and both EOI
forms. It delays completion through virtual IF, IMR and a higher-priority
ISR, then requires a single pending IRQ7 and three further bounded
completion waits. It checks real IRQ7's ISR bit, mixer cause, DSP ACK,
master-only EOI and original stack/FLAGS restoration.

All 48 combinations already complete on the unchanged interrupt model.
This is an audit probe, **not a before/after reproduction of the ROTT
freeze**. It models ordinary guest work and does not claim execution of
the complete library or its `clock()` implementation.

The supplied serial excerpt shows the transition from PM to a sustained
RM INT loop, but contains neither vector identities nor CS:IP. The full
serial log of run `cc491415` has the same omission; that run's overlay and
BOOT.LOG are no longer present in its output directory. Therefore an exact
INT identity, guest wait site and causal fix cannot be established from
that capture alone.

## Decision and next evidence

The independent BIOS polling extension finds a reproducible defect:
with guest IF=0, a pending SB block and repeated INT 16h AH=01h/11h calls,
the pre-fix synthetic BIOS never opens an IRQ window. The completion wait
times out with IRR7 set, ISR7 clear, IRQ7 unmasked and the DSP cause high.
This is a class reproduction; the missing vector information still prevents
identifying it as SNDSETUP's particular wait.

The [DOSBox keyboard BIOS](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/bios_keyboard.cpp)
installs `CB_INT16`; its
[callback generator](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/cpu/callback.cpp)
emits STI before the native callback and IRET afterward. Likewise,
[SeaBIOS keyboard code](https://github.com/coreboot/seabios/blob/master/src/kbd.c)
calls `yield()` before even an empty nonblocking key check, and
[SeaBIOS stack/IRQ code](https://github.com/coreboot/seabios/blob/master/src/stacks.c)
implements that IRQ opportunity with STI/NOP/REP NOP/CLI.

Emulate the BIOS's own IRQ-enabled execution when serving INT 16h. Keep
the caller's stacked FLAGS unchanged except for the existing service
results: the BIOS IRET restores its original IF, including IF=0. This
opens delivery during BIOS execution without changing a foreground CLI
or repairing PIC/DSP state. Retain the established EOI, edge-merging and
completion-guard semantics. The regression requires a real IRQ7, DSP ACK,
specific EOI and correct return to the IF-clear caller.

Before the change, the probe times out after 32 AH=01h polls with
`cause=1 irr=80 isr=00 imr=7f vif=0`. After the change, both AH=01h and
AH=11h finish in the first poll in all six delivery modes, acknowledge
exactly one IRQ7, preserve the caller's IF=0 and return ZF for the empty
keyboard buffer. The no-window negative control uses INT 1Ah and preserves
its pending IRQ until the guest executes STI. The counters reproduce 200
original INT 1Ah dispatches, 200 synthetic INT FEh dispatches and 200 BIOS
services, with distinct serial `path=int` and `path=bios` rows.

The implementation exposes the existing five-second `vm_perf_vector` ranking on serial only
when an SB entry has waited at least 500 ms. Include a coherent guest
PC/mode/IF and both PICs' IMR/ISR/IRR plus the completion-guard owed bitmap.
Reuse the existing disk counter banks: no new per-vector storage or work
on each port/INT, no guest instruction tracing and no interrupt-state
changes. This allows the lead's next SNDSETUP run to distinguish an IRQ
gate from a particular reflected BIOS/DOS loop. The requested causal fix
for the original ROTT run remains unconfirmed until that evidence is
available; the BIOS polling class has its own failing-before regression.
