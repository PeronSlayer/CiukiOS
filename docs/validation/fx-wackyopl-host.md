# fx-wackyopl: FM timers and SETUP initialization

Research checked on 2026-10-30. Host evidence and commands are recorded in
`build/codex/fx-wackyopl-report.md`; game execution remains the lead's check.

## Sources and implementation decision

- [Yamaha YM3812 data sheet](https://www.ardent-tool.com/datasheets/Yamaha_YM3812.pdf),
  register map and bus timing: address/data writes and status reads describe a
  peripheral with independent timers, not timers stopped by CPU scheduling.
- [Yamaha YMF262 data sheet](https://www.bitsavers.org/components/yamaha/YMF262_199110.pdf),
  registers and status: timer resolutions are 80 and 320 microseconds; status
  bits 7/6/5 report IRQ/timer 1/timer 2. Reset clears the flags.
- [Yamaha YMF289B data sheet, section 3.2](https://map.grauw.nl/resources/sound/yamaha_ymf289b.pdf)
  explicitly distinguishes YM3812's initial status 06h from YMF262's 00h.
- [DOSBox Staging OPL implementation](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/opl.cpp),
  `Timer`, `OplChip::Read/Write`, `Opl::PortRead`: timers sample the independent
  PIC clock, use 80/320 us prescalers, retain masks/reset semantics and expose
  OPL3 low bits as zero. Its ISA reads also consume modelled CPU time.

The YMF262 CPU-interface table specifies status reads with both A0 and A1
low. Match DOSBox's FFh return on data/bank-1 ports; bank-1 reads must not
impersonate another timer status or change OPL3 identification in OPL2 mode.

At base `4f776c20c`, CiukiOS selected `v->pit.us` for OPL status whenever TSC was calibrated.
That clock deliberately excludes descheduling and monitor waits. Consequently
an INT 15h/86h wait can finish without advancing the FM timer; the uncalibrated
alternative also saturates its I/O offset at 999 us. Neither is an appropriate
clock for the free-running FM timers. Use an independent monotonic peripheral
clock, including elapsed wall time and the same one-us ISA charge in both I/O
paths. Keep PIT foreground pacing and PCM/event timestamps unchanged. Freeze
and rebase this clock at the existing full-screen suspension boundaries.

The scheduling conclusion is a hardware inference from the chip oscillator
and timer definitions, corroborated by DOSBox's independent PIC time source.

The older mixed PIT/OPL pacing fixture expected the FM flag to remain clear
after 50 ms off CPU. Replace that expectation with an overflow while keeping
its assertion that the PIT latch and foreground accounting do not move.

## fx-oplfix: Amendment 1 timer observations

The amendment leaves the round-1 clock and game investigation unchanged.
The [YMF262 data sheet (alternate mirror)](https://map.grauw.nl/resources/sound/yamaha_ymf262.pdf)
is the hardware register reference; the original Bitsavers URL returned HTTP
403 during this check. For the precise running-counter reload ordering, the
checked [DOSBox Staging implementation](https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/main/src/hardware/audio/opl.cpp)
calls `Timer::Update` before `Timer::SetCounter` for both 02h and 03h.
`Update` retires elapsed cycles with the previous interval; `SetCounter`
changes the reload interval without changing the current trigger.

CiukiOS must likewise update the selected timer before replacing its period.
Otherwise unobserved overflows are later calculated with the new interval,
shifting the current deadline. The audio snapshot must refresh status before
copying timer timestamps, within its existing IRQ-protected section, because
that status call can be the first observation of an overflow.

The independent host regression covers both timers at 388h, 220h and 228h:
first observation via snapshot, counter replacement after multiple elapsed
cycles, reset, the old current deadline and the following new reload deadline.
Commands and before/after results: `build/codex/fx-oplfix-report.md`.

## SETUP finding

The local shareware archive contains a nested ZIP, `WWSW11.SHR`. SETUP.EXE
embeds a DOS/4GW LE application and the Apogee Sound System. The music choices
use protected-mode code; the FM writer uses 388h/389h, six status reads after
an address write and 35 after a data write. There is no standard timer chip
detection in this FM initialization path. The generic timer probe described
in the directive is therefore additional compatibility coverage.

The unknown-error branch is reached for music error 6, returned when a DPMI
0600h memory lock fails. The error formatter only handles -2 through 4. Both
SoundBlaster and AdLib music run this prerequisite before FM initialization.
The red box alone cannot identify which memory lock failed. The lead needs
runtime evidence of that call before attributing the game failure to a
particular kernel check. File offsets and the error-dialog call chain are in
the scratch report; no game instructions or assets are added to the repository.

The dialog calls DOS AH=0Bh/08h for keyboard input after displaying the error.
The protected-mode DOS reflection reaches `ciukidos_read_key` and its INT 28h
idle callout (`src/boot/floppy_stage1.asm:899`, `:916`, `:1176`, included by
the unified `src/runtime/ciukidos.asm`). This explains the real-mode idle
window without a child process or a TSR music-driver load.

## Host result

The independent standard-detection matrix made 1,728 attempts over V86/PM32,
scalar/burst, 388h/228h/220h, calibrated and fallback clocks. The baseline
failed 432 detections; the implementation failed none. Eight additional
suspend/status cases passed. The existing calibrated ISA probes still retire
exactly 1,320 us per twelve detections with PCM frozen.

The complete DOS VM harness finished 66,749,055 checks. Audio and joystick
executables completed their functional assertions, and the i686 compilation
checks passed. Sanitized executables then exited with LeakSanitizer's fatal
thread-scan error under the sandbox; leak detection remained enabled. These
are not green leak-check results. Kernel latency finished 16 tests, OK with
one repository-reported sanitizer skip. Exact commands/results and remaining
game/DPMI evidence are in the report.
