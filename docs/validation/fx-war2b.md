# fx-war2b: Warcraft II after img44

Research checked on 2026-11-13. Host investigation for
`docs/directives/fx-war2b.md` (in git history); image and hardware qualification belong to the lead.

## Sources and decision

- Intel, [SDM Volume 2A, September 2006](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366621.pdf),
  INC (3-459), DEC (3-260), and
  [80386 OUT](https://pdos.csail.mit.edu/6.828/2018/readings/i386/OUT.htm): INC and DEC preserve
  carry and replace OF/SF/ZF/AF/PF. MOV, JMP and OUT do not replace these
  arithmetic flags. Compare the counted palette loop with the scalar CPU
  path, including the last native DEC/JNZ, rather than assuming the new
  direct INC changes its meaning.
- VESA, [VBE Core Functions 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  functions 02h, 05h and 08h: mode selection, bank selection and DAC width
  are separate operations. Bank changes within 101h are not mode changes.
- J. D. Neal, [FreeVGA color registers](https://www.scs.stanford.edu/22wi-cs212/pintos/specs/freevga/vga/colorreg.htm):
  write index at 3C8h; RGB components at 3C9h advance the index after each
  triplet. Compare pending components, index wrap and complete CLUT state.
- Microsoft, *Windows 98 Resource Kit*, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_3.htm`, Running Games
  (330–333): Windows manages DOS foreground/video policy, with Alt+Enter
  switching presentation. Keep the existing Win9x VMM/VDD model; this is
  unrelated to NTVDM.
- Linux **v6.1**, [`kernel/futex/waitwake.c`](https://github.com/torvalds/linux/blob/v6.1/kernel/futex/waitwake.c),
  opening ordering discussion and `futex_wait_queue`: a published condition
  and waiter registration must be ordered to prevent lost notifications.
  [`kernel/time/timer.c`](https://github.com/torvalds/linux/blob/v6.1/kernel/time/timer.c),
  `round_jiffies_common`, separates coarse background timers from explicit
  requests. Retain 250 ms idle storage housekeeping, but explicitly wake the
  writer for a requested log durability watermark. Publish the retained
  request before waking; take the event sequence before rechecking that
  condition at wait registration. This preserves nonblocking notification
  and prevents lost wakes before or during the wait. Do not wake on each
  ordinary log record.

## Supplied trial

The private log was read in place; only derived findings and line references
are recorded here. Image identity starts `2d552371`, pid 29, VM 1 generation
5388, lines 2173–3382.

- The first fullscreen entry starts at tick 110855 and grants the guest at
  115346 (4491 ms). The VBE 101h entry starts at 120606 and grants it at
  126398 (5792 ms). Most non-firmware entry steps are spaced approximately
  250 ms apart. The second entry crosses the desktop's five-second ping
  deadline (line 2976); its pong clears the warning after entry (3080).
- The source matches that delay: `storage_writer_wait_ms` now defaults to
  250 ms (fx-idle43); `display_fullscreen_checkpoint` waits for
  `bootlog_sync` at every entry step. Sync publishes a watermark, but does
  not notify the storage writer. The cache's existing ordinary kick is
  consumed before waiting and only rechecks dirty-data deadlines, so a bare
  notification without a retained explicit request would still race.
- Mode 13h changes to VBE 101h, then text on exit. Both ordered fullscreen
  returns succeed, at 178/179 ms. The native SuperSavage provider refuses
  the active LCD configuration and the firmware provider succeeds. These
  records do not establish graphics corruption or a failed mode set.
- Counted DAC bytes are 3064, 193823 and 156858 in banks 2–4. Bank 4 spends
  275080 us in VGA I/O in 5000 ms, versus 2878804 us overall monitor work.
  Palette batching remains active; aggregate counters cannot prove colors.
- Keyboard records report no queue drops or partial insertion. The key
  telemetry's `lost` field is not proof of dropped guest keys. There are
  mouse-related lean refusals, but no mouse-coordinate/callback trace in
  this interval, so mouse correctness cannot be inferred from it.
- Audio has nonzero PCM/OPL output, zero physical halts/underruns, no lost
  IRQ0, and recorded DSP entry maxima of 993/2476 us. The final output row
  has 18 source-starved frames; this is not a transport halt. Two OPL
  quality modes alternate during load/entry. No audio policy is changed.
- The DPMI failures are unsupported vendor/version queries and a rejected
  selector release. The program exits through INT 21h/4C00 with code zero,
  zero exceptions, followed by normal cleanup. Watchdog returns name mode
  changes, not a fault or lack of progress. The earlier forced-session data
  loss notice is a separate persisted-data observation, not proof that this
  session crashed.

The reproducible defect addressed here is the missing wake for synchronous
checkpoints exposed by coarse idle waits. It explains the entry stalls and
temporary unresponsive warning. The owner's unspecified in-game symptom
must still be checked on hardware; do not claim this proves its whole cause.

## Implementation and host evidence

`storage_boot_services_service` binds the active logger to its cache writer.
`bootlog_sync` and a newly advanced `bootlog_try_sync` watermark notify that
writer after releasing the RAM lock. A request predating binding is also
notified. Binding another VFS does not redirect the active sink.

The cache retains explicit service demand across its next wait and rechecks
it after sampling the wake event's sequence. Notification takes no cache
mutex. Ordinary dirty-data kicks retain their existing coalescing; ordinary
log capture adds no wake. The next service turn consumes the request and
restores the unchanged idle and dirty-data deadlines. No durability step,
firmware mode sequence, DAC loader, scheduler, input, audio or memory policy
is replaced. There are no new panic paths or public wire/SDK changes.

After a successful bounded drain, outstanding explicit watermarks request
another turn only if data was written or a commit completed. This covers
large requests and older/newer overlapping binders without chasing ordinary
post-write log tails or retrying a failed sink in a wake loop.

The old cache fails the new pre-wait request assertion. The new focused
filesystem runner passes ASan/UBSan with its existing LSan-off policy. Its
deterministic injection publishes between the initial readiness check and
event-ticket capture and forbids entry into timed sleep. The logger model
completes twenty synchronous checkpoints in one model tick each, preserves
pre-bind requests and rejects unrelated sink bindings. This is a wake-path
proof, not a measurement of physical disk or firmware latency.
The large-watermark regression fails before the continuation change, then
finishes in two bounded turns. Three overlapping watermarks receive each
required continuation; a failed commit receives none. The production FAT
binding regression passes with the normal logger-before-storage shutdown.

The key diagnostic's `lost` comes from `dosvm_kbd.c::exposure_lost`, not its
queue-drop counter. `audio_vm.h` defines `starved` as silent output frames
while the DSP lacked data. These distinguish lost observations/source frames
from lost guest keys/physical transport failures in the supplied capture.

The unchanged DAC implementation passes 36 CPU-reference cases, with every
one of 257 components compared in each case: all source registers, carry
states, flat/nonzero segment bases, a source-page crossing and all pending
RGB phases at index 255. A further 54 identical-code scalar/burst pairs
cover windowed VBE and physical six/eight-bit DAC transports, 1/2/769-byte
loads, full register/flag state and the final DEC/JNZ. The physical side uses
the existing independent register bus. The existing native INC oracle,
source-fault guards and 333 live-owner interruption replays also complete.
No palette mismatch has been reproduced, so the direct INC optimization
remains unchanged.

The DOS sanitizer process completes 3,630,678 assertions, then exits with
LeakSanitizer's sandbox/ptrace error. This is not a green sanitizer run;
leak detection was not disabled. Exact commands, final filesystem results
and remaining checks are in
`build/codex/fx-war2b-report.md`.

| Host check | Result |
| --- | --- |
| `nice -n 19 bash scripts/test/host_fs_tests.sh --writer-wake` | PASS, ASan/UBSan under the runner's unchanged LSan-off policy; pre-wait/ticket race, large/overlapping targets and error continuations covered. |
| `nice -n 19 bash scripts/test/host_fs_tests.sh --storage` | PASS, 5524 checks, production binding and idle/census deadlines, clean independent FAT check. |
| `nice -n 19 bash scripts/test/host_fs_tests.sh` | Initial broad run: 78/79 groups pass. The new fixture left the logger open before backend shutdown; corrected to use the existing logger-first order and verified by the identical storage group above. The whole broad command was not repeated. |
| `nice -n 19 python3 tests/host/fs/kernel_compile.py` | Final source: PASS, 93 translation units with canonical flags and permitted helper-symbol check. No OS image built. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm-war2b` | 3630678 assertions complete; process exit BLOCKED by default LSan's ptrace restriction. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --abi` | 4161 i686/native assertions complete; fallback process exit BLOCKED by LSan. Separate devctl uniqueness check passes, 108 commands. Public ABI/SDK layouts are unchanged. |
| `nice -n 19 python3 scripts/gen_api_reference.py` | PASS, no generated-reference diff. |

The original cache also fails the final regression's retained-request check
at line 69. The bounded-drain regression fails before its continuation fix
at bootlog line 286. Both negative controls and their exact commands are in
the implementation report. No leak-detection override or supplemental plain
run was used to turn blocked DOS/ABI sanitizer exits into passing results.

## Lead's hardware checks

Use the next qualified image's SHA-256 and retain its serial/disk records.
Measure both logo-mode and 101h entry: repeated 250 ms checkpoint waits and
the temporary DOS Box unresponsive warning should disappear; BIOS calls
and actual disk latency remain separately measurable. Confirm idle storage
still coalesces without a writer busy loop and that durable checkpoints
remain present.

Exercise intro/menu palette fades, then gameplay in the window and full
screen. Check colors and pointer alignment, edge motion, clicks and unit
selection, Enter/Escape make/break delivery, music, speech and effects.
Repeat Alt+Enter and the 13h-to-101h transition, then exit normally. Check
mode/provider results, DAC batching, source starvation, DSP IRQ latency and
DPMI exit/exception records. If the original symptom persists, identify its
scene and whether it affects graphics, controls, sound or progress before
choosing another runtime change.
