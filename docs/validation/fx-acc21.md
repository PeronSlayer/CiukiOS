# fx-acc21: gameplay return and keyboard exposure

Research checked after `date -Iseconds` on 2026-11-05. This record covers
host evidence; it does not qualify a rebuilt image or a game replay.

## Research and implementation decision

The supplied img21 Shadow Warrior run is `90aca159`, and Wacky Wheels is
`f2a26e9a`, both on image
`334e8c2d6fe4f2ee31a5ee821acbfe18a4bd2a8f994f3cfc08339a7f3a5c9bd8`.
All supplied input screenshots were inspected in sequence. Shadow Warrior
enters gameplay, opens its menu, but the quit sequence's Up leaves New Game
selected; Enter opens Episode, followed by Skill. Wacky Wheels opens the
race menu, moves to Leave Race, returns to track selection, cycles the cups
with Down, and ends back at the main menu. Both applications keep running.
These captures establish return failures and missed expected menu states,
not a crash or a particular instruction-level timing interleaving. Keyboard
records show no drops or flushes. The existing `paced=0` records also mean
the catch-up floor cannot be assumed to have protected these presses.
The additional available img21 Wacky run `ae3ec73e` was also inspected
step by step in the lead's beta-img21 checkout. It follows the same menu
sequence; its aggregate keyboard records contain one paced break, zero
drops and zero flushes. This does not establish which application sample
missed an input.

Primary sources checked before product changes:

- [HP 361834-001, sections 5.6 and C.2](https://h10032.www1.hp.com/ctg/Manual/c00236571.pdf):
  make, break, and typematic are distinct. No extra makes or omitted breaks
  are justified by a missed application sample.
- [DOSBox Staging keyboard transport](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/input/keyboard.cpp):
  queues ordered scan-code frames and handles typematic separately. CiukiOS's
  existing 200 ms catch-up adaptation is an implementation policy, not an
  8042 hardware requirement or a claim about Windows's timing.
- [3D Realms' released Shadow Warrior menu source](https://github.com/Azarien/shadow-warrior/blob/master/source/menus.c),
  `MNU_DoMenu`/`CONTROL_GetUserInput` call site and `MNU_PrevItem`:
  navigation samples input in the application loop; Up from index zero
  wraps to the last item. This CD-version source is corroboration, not a
  byte-identity proof for the pinned shareware executable.
- [DPMI 0.9 sections 2.3 and 2.4](https://www.phatcode.net/res/262/files/dpmi09.html):
  virtual IF and hardware interrupt handlers are separate from foreground
  application execution. Successful IRQ reflection alone does not prove
  that the application sampled a key.
- Local read-only Windows 98 Resource Kit `wrkc25_3.htm`, Running Games:
  Windows manages VM priorities and video-port monitoring. This concerns
  Windows 98 DOS VMs, not NT NTVDM; it specifies no 200 ms input policy.

Repository comparison: `kbd_pop` currently decides catch-up at the first
make read, solely from whether release is already queued. If the guest
reads the make inside IRQ1, then stays in handlers or is descheduled until
release, it has not had an application execution interval. Nevertheless
the later break is delivered without catch-up. This is the same collapsed
application press as the existing protected case. Conversely, extending a
press after foreground code ran can carry its make into Duke II's raw-scan
dialog wait (fx-acc19); that boundary must remain protected by regression.

Extend catch-up only when guest code read the make and **no foreground CPU
progress** occurred before its break reaches the queue head. Snapshot the
existing foreground cycle accounting, including an open guest interval and
retired foreground I/O, without charging other tasks or guest hardware
handlers. Start the existing bounded hold at that boundary for a newly
detected collapse. Also rebase an already queued collapse at this boundary
if a long handler used up its hold before the application could run. A new
`partial` keyboard counter distinguishes newly detected live-make
collapses from the existing queued case. Without calibrated cycle
accounting, keep the existing live-input behavior. Keep byte order, full
E0 breaks, BIOS-only input, reset,
focus cancellation, and command replies. No title/opcode detection, extra
typematic, priority change, or calibration change is justified.

This closes a deterministic host-reproduced policy gap. The supplied
aggregate records cannot establish that this exact interleaving caused
either game's missed sample; lead replay is required. A press with actual
foreground execution can still fall between application samples. That
broader case must not silently restore the blanket live-press hold that
regressed Duke II.

## Protected-mode and class audit

The supplied Shadow Warrior log reports `cpuid_vme_pvi=0`, `vme=off` and
`pvi=off`. The new fx-t20-dospm path is guarded by that CPUID capability and
does not execute on this QEMU profile. Its software fallback still needs
the broad DOS host suite; these captures cannot qualify native PVI.
The input rule is shared by V86, PM16, PM32, reflected real-mode handlers,
ordinary keys, and E0 keys. Test each route and retain the existing live-key,
sampled-input, Raptor, FIFO-wrap and video lease regressions. The existing
fx-acc18 input audit identifies the other sampled-state consumers; rerun
their unchanged recipes when qualifying the new image.

The new host matrix has 756 cases: six IRQ routes, double-read/BIOS-chain/
EOI-first handlers, seven ordinary/E0/Print Screen keys, queued and live
makes, and long-handler/off-CPU/post-IRET release schedules. Another 24
cases check open foreground CPU/I/O accounting, unavailable calibration
and BIOS-only consumption. The existing Duke II triggering-Q regression
is retained; its Y model now explicitly executes 10 us of application CPU
to represent consuming the confirmation after IRQ1 returns. That interval
is a fixture action, not a new timing threshold or a measured game period.

Exact host commands, results, missing historical records, replay commands
and remaining attribution limits are recorded in
`build/codex/fx-acc21-report.md`.

## Remaining P2: immediate interrupts at every return

The subsequent lead review, `fx-acc21-review-0248.md`, correctly rejects
physical IF-clear as proof of application execution after IRET. Rechecked
[Intel SDM volume 3A, sections 5.5–5.8](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf):
interrupts save the next instruction's address, including an interrupt
immediately after IRET; REP can be interrupted with unchanged EIP and
updated registers. DPMI 0.9 sections 3.1.4/3.2 and the local Resource Kit
Running Games paragraph were also rechecked. The previous same-mode
IF-clear justification below is superseded.

Decision: retain total CPU, PIT and performance accounting, but withhold
an unconfirmed return interval from the keyboard's foreground clock.
Save the outgoing guest execution state on fast, lean, ordinary and worker
returns. At the common entry import, before physical input dispatch,
resolve it against the actual saved execution state. Changed PC, general
registers, stack or arithmetic/direction flags establish progress, including
REP iterations; an identical state supplies no such evidence. Ignore
kernel stack scratch, vector/error metadata and RF (which faults can set).
Keep withheld intervals across descheduling, and retain retired foreground
I/O as independent progress. There is no cycle threshold and the exact
keyboard clock equality and existing 200 ms catch-up floor remain.

This is deliberately conservative: a loop returning to the same observed
state is indistinguishable from zero instructions without instruction
tracing or a hardware retirement counter. Such an interval cannot prove
an input sample and may receive the bounded catch-up hold. This does not
claim an exact native instruction count or runtime game attribution.

## ESPFIX P2 follow-up: expected post-IRET stack state

The lead's `fx-acc21-review-0333.md` identifies a return-side register
change that supplies no evidence of guest execution. Rechecked the
[upstream Linux ESPFIX32 return code](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/entry/entry_32.S),
`CHECK_AND_APPLY_ESPFIX`: IRET to a 16-bit stack does not restore ESP's high
word. Linux compensates through its ESPFIX segment. CiukiOS's
`arch_espfix`/`arch_espfix_prepare` and `trap_return` instead deliberately
return a zero high word. Thus an outgoing `ESP=12340800h` resumes as
`00000800h` on SS.B=0 without a client instruction.
[Intel SDM volume 3A, sections 3.4.5 and 16.3](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf)
distinguish the stack's B bit from the code's D
bit; [DPMI 0.9, sections 3.1.4/3.2](https://www.phatcode.net/res/262/files/dpmi09.html)
distinguish host return work from client execution. The local Resource
Kit's Running Games paragraph remains unrelated to ESPFIX mechanics.

Decision: normalize only the saved expected return ESP to its post-IRET
value for a protected-mode ring-3 return to a decoded SS.B=0 descriptor.
Compare the actual arriving ESP in full. Preserve full expected ESP for
SS.B=1 and V86 returns, and determine stack width from SS, independently
of client/code bitness. Do not alter the outgoing hardware frame, ESPFIX,
raw accounting, or keyboard timing. The existing independent
`iret_user_esp` model must transform the regression's incoming frame before
any modeled guest instruction; use a nonzero outgoing high word across
ordinary, lean, fast and worker routes. Check unchanged execution and
actual PC/register/flags/SP/high-ESP progress for both stack widths and
timer/input interrupts.

The extended return matrix reproduces the missing hold on the committed
pre-fix product, then passes all 480 cases with the normalization. Together
with the existing collapse/control/worker cases there are 1,262 scenarios.
The focused keyboard suite completes 7,885,705 functional checks, then
fails LSan shutdown under the sandbox's ptrace restriction; no sanitizer
settings were changed. The plain repository cost-fixture recipe separately
passes the 480-case return selection (1,386,153 checks, exit 0). Current
exact commands, broader checks and remaining lead work are recorded in
the report; earlier all-return counts below are historical.
The broad DOS fixture completes 179,179,596 functional checks, maximum
record 237 bytes; its command exits 1 with 11 of 24 groups blocked at LSan
shutdown. The fresh plain fixture separately passes 7,885,705 keyboard
checks, the existing live-key/lease/REP controls and 903,488 PM/PVI checks.
Five target VM units compile with canonical flags and the 4 KiB frame
bound; both unchanged calibration validators pass. Sanitizer completion
and runtime/image qualification remain with the lead.

## Earlier P2 follow-up: kernel return bridge

The lead's `fx-acc21-review-0203.md` identified an accounting error at the
mode-change return: `dosvm_trap` opened phase 1 before `v86_leave`, whose
STI can permit descheduling before the worker re-enters the application.
The worker then charged those kernel cycles to `foreground_cycles`.
The original post-IRET fixture froze TSC through this bridge and missed
the defect. DPMI 0.9 [sections 3.1.4 and 3.2](https://www.phatcode.net/res/262/files/dpmi09.html)
explicitly distinguish the host's ring-0 stack and mode-switch reflection
code from the client. Rechecked these sections and the primary sources
above, plus the local Resource Kit's Running Games paragraph, before this
follow-up. None specifies CiukiOS's input catch-up floor.

Decision: keep mode-change returns in monitor phase through `v86_leave`
and the worker's preparation (stack prefault, IRQ arbitration and VME/PVI
setup). Open guest phase only at the final IF-clear entry boundary.
The initial same-mode assessment relied on physical IF remaining clear
through IRET. That assessment is superseded by the all-return correction
above: an immediate post-IRET interrupt still needs protection. Keep exact
foreground equality; an observed short application interval still qualifies.
Advance TSC by ten cycles in the reflected PM16/PM32 post-IRET matrix
cases before switching out; those cycles represent kernel bridge work,
not application execution. Retain the open-CPU/I/O negative controls.
Two additional cases run the actual worker after reflected PM16/PM32
IRQ1 returns. Its stack is in the paged pool so stack prefault reaches
the existing preemption seam. That seam advances ten kernel cycles,
switches out for 300 ms and releases the key before re-entry. Both cases
require catch-up before application execution and verify that ten cycles
of subsequent application CPU still count. The focused host run passes
all 782 scenarios and 6,505,536 checks; sanitizer shutdown remains blocked
by the sandbox's ptrace restriction. The report separates this from a
completed sanitizer pass.
The final broad DOS host run passes 177,799,315 functional checks (maximum
record 237 bytes), with 11 of 24 groups blocked by the same LSan restriction.
The canonical runner's plain cost-fixture binary also passes the keyboard,
fx-acc19 lease/REP and protected-mode/PVI selections, and all five VM target
units compile with the canonical i686 warning/frame limits. Runtime image
and game qualification remain with the lead.

The all-return correction passes 1,022 scenarios, including the additional
240 cases across every return route. The final focused suite completes
7,194,689 functional checks; the broad DOS VM fixture completes
178,488,580 checks with a maximum record of 237 bytes. Their commands exit
1 because LSan cannot finish under the sandbox's ptrace restriction (three
of five focused groups and eleven of twenty-four broad groups). No leak
detection settings were changed. The broad runner's plain cost-fixture
binary separately passes keyboard, lease/REP and 903,488 PM/PVI checks;
all five target VM units compile and both unchanged calibration validators
pass. Independently restoring each old fast, lean, ordinary or worker tail
reproduces the missing catch-up hold. Exact commands and logs are in the
current all-return verification table of `build/codex/fx-acc21-report.md`.
