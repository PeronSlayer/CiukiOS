# DOS prompt window latency

Research and implementation record, 2026-11-16. Scope: `fx-doswinlag`;
host evidence does not qualify a T23 image.

## Sources and decisions

- Microsoft Windows 98 Resource Kit, local read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc27_3.htm`, MS-DOS-based
  Programs / Idle Sensitivity, and `wrkc25_3.htm`, PIF `dit` (Detect idle
  time). Preserve configurable idle detection and per-program policies.
- [Microsoft Virtual Device Adaptation Guide, chapters 18 and 25](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  Release_Time_Slice, Wake_Up_VM and VDD_Get_ModTime describe cooperative
  release, input wakeup and video-activity observation. This is the enhanced
  Windows VMM lineage; NTVDM is not the model used here.
- [SeaBIOS keyboard implementation](https://github.com/coreboot/seabios/blob/master/src/kbd.c),
  `dequeue_key`: a blocking read waits for IRQ; a nonblocking peek preserves
  the key and reports ZF. Keep hooked handlers, IF/shadow/ISR guards and PIT
  deadlines. Never turn a game's arbitrary keyboard peek into a blocking read.
- [FreeCOM cgetch](https://github.com/FDOS/freecom/blob/master/lib/cgetch.c):
  command input uses DOS AH=07h. Its console driver's BIOS/prompt idle calls,
  rather than an assumed application-level INT 16h loop, must be observed.
- [QEMU 9.2 VGA text renderer](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c),
  `vga_draw_text`: cache character/attribute state and damage changed text;
  font, palette and cursor state participate. Apply the same dependency
  principle to Ciuki's existing scanout semantics, including split/pan/wrap,
  font banks, underline, blink and nine-dot line graphics. No upstream code
  is copied.

## Baseline interpretation

Private T23 capture `boot-000001-d5d3cc3b-aa2fc192e0ce987e.log` was read in
place; no raw private material is copied into tracked files. Periodic VM
records cover approximately **two seconds**, not one (about 37 default
18.2 Hz IRQ0 deliveries); detailed banks identify their own `ms` interval.
Idle prompt examples have 561–673 exits per interval, `busy_pm=6..7`,
38–44 INT 28h blocks, and about 6.7–7.8 ms in the hottest real-mode INT path.
These already sleep rather than spinning. The cited CPU `710` permille
example coincides with `pm=71471`, INT 21h/AH=2Ch and Sound Blaster ports;
it is protected-mode workload evidence, not an idle FreeCOM measurement.
Do not globally relax lean safety guards or alter timer/game priorities
on the basis of that example.

The four recorded DOS Box first frames have window delays 973, 1788, 1802
and 1127 ms. `window_ms` includes everything between process launch and
desktop handling CREATE_WINDOW. The old client allocated and mapped both
640x480 surfaces and loaded legacy clipboard settings before sending it.
New stage measurements are needed to separate cold disk/profile work,
surface setup, desktop dispatch and VM boot on the next T23 trial.

## Implementation and verification

The implementation and exact host results are recorded in
`build/codex/fx-doswinlag-report.md`. Keep default PIT behavior, full-screen
ownership, graphics presentation and lean eligibility unchanged. Text work
must be proportional to changed cells; cursor movement and blink must not
force conversion of the whole 80x25 framebuffer. Input wakes must not wait
for the 55 ms BIOS timer deadline. The final physical CPU share and click to
echo/startup bounds require the lead's acceptance run and T23 capture.

The change retains index rows for text comparison, rasterizes a cell's
dependencies once per scanline, writes only changed pixel runs to the guest
surface and only differing transformed pixels to the native text viewport.
Scanline damage remains the public protocol. Native text input waits are
bounded at 7 ms; graphics retains its previous wait/cadence. Prompt empty-poll
counts survive host tick boundaries, with a 55 ms gap limit and unchanged
sensitivity thresholds; EXEC/PM/graphics/full-screen workloads retain their
previous heuristic. CREATE_WINDOW now precedes guest-surface allocation and
clipboard setup, with per-stage duration records for hardware measurement.

Final host backend: 185088316 assertions passed before LeakSanitizer's sandbox
thread-inspection failure. The full DOS command exits 1 (24 groups, 11
failures: ten LeakSanitizer shutdown failures and the existing VME fixture's
`proc_task_switch` macro collision). Launch/frame/exit/close/full-screen/PIF,
audio-cost, exit-cost, guest EXEC, DPMI16 and EMS-quit groups passed. Seven
native lifecycle unittest cases passed. The viewport/properties fixture
reached its final PASS before the same LeakSanitizer shutdown limitation.
No leak-detection setting was weakened.

The new deterministic backend case observes a key wake after 1 ms, a VIDEO
event before the preceding frame deadline, 284 written surface bytes and
8960 converted indexes for one echo plus the old/new cursor, identical to a
forced full render. Idle/repeated-store presents write no pixels. The native
Fit test checks every output pixel, at most two damaged rows for a single
source-pixel change, and zero repeated-text damage. These are host evidence,
not measured T23 echo or startup latency. Hardware acceptance remains open.
