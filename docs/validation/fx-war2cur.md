# fx-war2cur: Warcraft II's mouse pointer moves in steps

Written 2026-11-24 10:04 CET in `CiukiOS-wt-war2cur` (branch `wt/war2cur`,
from `710c8242e`). Host evidence only: no QEMU, no image, no hardware run.
Directive: [fx-war2cur](../directives/fx-war2cur.md).

## 1. Sources

- Microsoft, *Windows 98 Resource Kit*. Read locally and read-only.
  - `wrkc24_3.htm`, "Configuring the Mouse". The protected-mode VxD mouse
    driver serves Windows programs and MS-DOS programs, in a window and
    in full screen. It "provides smooth, reliable input". No real-mode
    MOUSE.COM is needed.
  - `wrkc28_3.htm`. VMOUSE.VXD and MOUHID.VXD are the mouse devices;
    serial, PS/2 and HID reports feed one VMD path.
  - `wrkc25_3.htm`, "Running Games". Windows 98 manages a game's
    foreground and background priorities, exclusive priority, video
    memory and video port monitoring. A full-screen game owns the
    adapter.
  - This is the Windows 9x VMM model, not Windows NT's NTVDM.
- Microsoft, [Windows 3.0 DDK Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  section 16.5.1.
  - VPICD simulates hardware interrupts into VMs.
  - Event procedures simulate "an interrupt into a VM the next time the
    VM is scheduled".
  - "High-priority device events, such as interrupts that must be
    serviced in a timely manner" get execution boosts.
  - The guide has no VMD chapter. It does not state the exact rate at
    which VMOUSE calls the INT 33h user routine.
- DOSBox 0.74, [`src/ints/mouse.cpp`](https://sourceforge.net/p/dosbox/code-0/HEAD/tree/dosbox/trunk/src/ints/mouse.cpp?format=raw).
  - `MOUSE_DELAY 5.0`: at most one virtual IRQ 12 every 5 ms.
  - `Mouse_AddEvent` drops a motion event while another event is
    queued. Motion therefore coalesces, and the handler reads the
    position at dispatch (`reg_cx=POS_X`).
  - `in_UIR` blocks a nested user-routine call. Events wait until the
    routine returns.
  - Function 1Ch (interrupt rate) is accepted and ignored.
- DOSBox-X, [`src/ints/mouse.cpp`](https://raw.githubusercontent.com/joncampbell123/dosbox-x/master/src/ints/mouse.cpp):
  `mouse_report_rate = 200` by default, user-configurable, with
  `MOUSE_DELAY = 1000.0 / rate`. Motion and wheel events coalesce the
  same way.
- DOSBox Staging, [`mouseif_dos_driver.cpp`](https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/main/src/hardware/input/mouseif_dos_driver.cpp):
  `delay_ms = 5` between callbacks. Pending relative motion is drained at
  each delivery.
- Microsoft Mouse Programmer's Reference and RBIL INT 33h. Already cited in
  [dos-mouse.md](dos-mouse.md): 0Ch is the user routine, 0Fh is mickeys
  per 8 pixels, 07h/08h are the ranges.

## 2. The trial

The evidence is the private BOOT.LOG of upd12r, read in place: lines
17331–18367. It covers DOS Box pid 48, VM 1, generation 37161, with
Warcraft II demo 1.20 under DOS/4GW Professional. The game was launched
from the desktop, switched to full screen and played. The T23 has a
SuperSavage IX. The mouse is a Logitech receiver (046D:C52B) on UHCI;
the PS/2 TrackPoint is also attached. Only derived figures are recorded
here.

| Record | n=4 (play, 5 s) | Meaning |
| --- | --- | --- |
| `fullscreen_mode mode=257 provider=firmware-video` | | 101h, set by 4F02h without D14 (windowed/banked model) |
| `vm_perf_vga fullscreen=1 vbe=257` | | VBE full screen, linear transport |
| `vm_perf_frames` | samples=97 gap_max_ms=111 updates=60 frames=19 | 97 copy flushes in 5 s, about 19 per second, with gaps up to 111 ms. The transport is designed for 10 ms (display.c `watchdog_main`) |
| `vm_perf_vector` | `int vector=fd ax=0001 calls=214` | 214 returns from the INT 33h user routine (the ROM's `INT FDh` at F000:1020) with motion, about 43 per second |
| `vm_perf_lean reason=mouse refused=1545` | | 1545 exits found a mouse call pending and took the ordinary tail to dispatch it |
| `vm_perf_share` | guest 373, monitor 446 permille | the VM held 82% of the CPU |
| `vm_perf_sched` | wait_ms=887/5 | the VM itself waited at most 5 ms for the CPU |
| `[cpu]` | dosvm#137 base 9, display-#101/#49 base 7, usb-hid#30 base 24 | the copy worker ranks below the foreground VM |
| `vm_perf_vector` | `pm vector=21 ax=2cf0 calls=48568` | the game spins on INT 21h 2Ch and never idles |

Windows n=2 and n=3, which include the mode changes, show 52 and 72
samples (gap_max 122 and 109 ms).

The earlier host trace (`war2-ems.log` of fx-dosmouse) shows the
installation: 0Ch with mask 1Fh at F000:1104 (DOS/4GW's DPMI real-mode
callback), and the ranges 0..1278 x 0..479 on 101h screens and
0..638 x 0..199 on 13h screens. Warcraft II therefore uses an event
handler, not polling; the 03h calls occur only at screen changes.

## 3. Where motion is delayed

1. **Input to INT 33h state: no batching.**
   - USB HID is completion-driven: UHCI IOC wakes the P_DEVICE
     `usb-hid` task. PS/2 is handled in its IRQ path.
   - Exclusive full-screen input bypasses the desktop:
     `i8042.c enqueue` calls `dosvm_fullscreen_input`, which updates
     `dosvm_mouse_event` at once.
   - The X and Y records of one report arrive back to back.
2. **Mickey/pixel ratio: exact.**
   - `dosvm_mouse_event` carries the remainder of `dx*8/ratio`.
   - In War2's 0..1278 range with the default 8/16 ratios, one mickey
     is half a pixel on each axis. Nothing is lost or rounded away.
3. **Handler dispatch: at the next eligible exit.**
   - `dosvm_mouse_dispatch` runs when virtual IF is set, outside a
     shadow and outside a running call. The lean and trap-entry routes
     refuse while a call is pending: the trial counted 1545 refusals.
   - Motion that arrives while a call is pending or running folds into
     the next call (`pending_mask`), as DOSBox's `in_UIR` does.
   - The VM had 82% of the CPU and waited at most 5 ms for it, so the
     records show no burst at this stage.
   - The trial had no record of received against delivered reports. The
     214 returns per 5 s are consistent with a 125 Hz mouse moved part of
     the time, but they do not prove it. Section 4 adds that record.
4. **The full-screen VESA path is the cause.**
   - 4F02h 101h without D14 keeps the bank window on VM RAM: the war2vbe
     design, with no LFB lease for a windowed mode
     (`dosvm_vbe_direct_enter`).
   - The game's stores, including the pointer it draws, reach the panel
     only through `dosvm_vbe_flush`. That flush runs in the display
     worker's `dosvm_fullscreen_poll`.
   - The worker is a P_NORMAL kernel task (level 7). The foreground VM
     is level 9, always ready, with the full 10-tick focus budget, and
     only the desktop group has the 5% reservation (fx-dossched).
   - The worker therefore ran only through the 100 ms starvation
     dispatch or when the VM blocked: 97 flushes and 111 ms gaps in 5 s.
     Each flush copied the frame as it was then, so the pointer appeared
     to jump between positions 50–111 ms apart.
   - The windowed DOS Box had the same problem with its presenter until
     fx-doswin3 round 3 gave the presenter a bounded turn ahead of the
     focused VM. The full-screen copy transport never got that turn.
   - Under Windows 98 a full-screen VM writes the adapter itself
     (`wrkc25_3.htm`), so its stores are visible at once.

## 4. Changes

1. **Presenter turn for the full-screen copy transport.**
   - `dosvm_fullscreen.c` adds `dosvm_fullscreen_presenter`. It names
     the display worker, through a weak `display_worker_task()`, when
     the frame copy is due. `FS_SCANOUT_MS` = 10 ms after the last
     flush; `fullscreen_scanout_tick` is set in the poll's linear branch.
   - It never names the worker before the first frame, nor during a
     hold, return, mode continuation, suspension or revoke copy.
   - It never names it for a direct LFB lease without a copy view, nor
     when another task holds the poll pin. A worker preempted inside its
     own flush keeps the turn until the flush ends.
   - `dosvm_task_present` (dosvm.c) returns it when no windowed
     presenter is waiting. The scheduler's existing bounds apply
     unchanged: the turn comes only ahead of the focused VM's
     preference, at most `PRESENT_SLICE` (4) ticks, never ahead of
     device work, the desktop share or a pending virtual timer/SB IRQ.
   - task.c is unchanged. The turn starts at the VM's next dispatch
     decision: at most 2 ticks with an active Sound Blaster
     (`dosvm_task_quantum`), 8 without.
2. **Guest mouse work before any presenter.**
   - `present_guards` adds a mouse call made pending by the VM, or a
     handler still running, to the existing in-service and pending IRQ
     guards. It applies to the windowed presenter (fx-doswin3) and to
     the new full-screen turn.
   - Windows 98's VMOUSE calls the INT 33h routine as the mouse
     interrupt's work. A frame copy does not delay it, and it is not
     interrupted midway.
3. **Record `vm_perf_mouse`.**
   - Written per 5 s disk window, only when the window saw pointer
     activity. Only the focused VM receives pointer input, so at most
     one VM writes the row.
   - Fields:
     - `in`: hardware reports that changed INT 33h state. Records
       within 500 µs of each other form one report.
     - `merged`: reports folded into a call another report had already
       made pending.
     - `out`: handler calls dispatched.
     - `polls`: 03h/05h/06h/0Bh reads.
     - `lat_us`: average and maximum latency from the first report of a
       call to its dispatch.
     - `cb_us`: the longest handler run.
     - `hin`/`hout`: histograms of the intervals between reports and
       between calls, in bins <4, 4–10, 10–20, 20–50 and 50–250 ms.
       Longer intervals are pauses and are not counted.
   - The counters live in the cadence window (`dosvm_cad_window`). The
     settings prefix that INT 33h 16h/17h saves and restores is
     unchanged.

No ABI, SDK, syscall or message number changes.

## 5. Host evidence

- `CIUKI_VM_WAR2CUR=1 build/host/dosvm_test`; also part of
  `CIUKI_VM_DOSMOUSE` and the full run. File:
  `tests/host/dosvm_war2cur_test.inc`.
  - **125 Hz stream through the real DPMI 0303h continuation**, for
    16- and 32-bit clients. The row is
    `in=125 merged=0 out=125 lat_us=50/50 cb_us=100 hin=0,124,0,0,0 hout=0,124,0,0,0`.
  - **Bursts.** Three reports during a running handler give
    `merged=2`. The next call is dispatched by the checked INT FD
    return itself, with a 16.1 ms latency. A 30 ms virtual-IF-clear
    section gives `lat_us` max 30000.
  - **War2's own full screen.** The run uses the T23 replay's 13h entry,
    4F02h 101h banked, bank 2 and the first frame, then 1 s at 1 ms
    ticks with 125 Hz reports. The game stores its pointer through the
    bank window 1 ms after each report, and the model runs the worker
    whenever `dosvm_task_present` names it.
  - Result: 100 flushes, gap_max 10 ms, and every pointer store on the
    panel within 6 ms. The guards (mouse pending or running, in-service
    IRQ, hold, return, foreign pin, lease without a copy, suspension,
    focus loss) each withhold the turn.
- `tests/host/dos_foreground_share_test.c`, `scanout_replay`, run through
  `test_kernel_latency.py`. This is the production run queues and
  budgets, with a foreground VM at level 9 on a 2-tick quantum. The
  desktop share and the img18 device band (210 µs/ms) run beside it,
  and the worker copies for 1 ms after each 10 ms sleep.

  | Case | Flushes / 5 s | gap_max | VM CPU |
  | --- | ---: | ---: | ---: |
  | presenter turn on | 454 | 11 ms | 649 ‰ |
  | control (no turn; before this change) | 23 | 211 ms | 735 ‰ |
  | quiet device band (20 µs/ms), turn on | 454 | 11 ms | 839 ‰ |

  The control gap comes from the 100 ms starvation dispatch: two turns
  are needed per 1 ms copy. The cost of the turn is the copy itself, at
  most one frame per 10 ms.

## 6. What the lead reads on the trial machine

Play Warcraft II in full screen for at least 10 s with the mouse moving,
then check BOOT.LOG in the vm-window probe rows:

- `group=vm_perf_frames`: `samples` about 450–500 per 5 s window
  (97 before) and `gap_max_ms` at most about 15–20 (111 before).
- `group=vm_perf_mouse`:
  - `out` close to `in`, with `merged` small. A 125 Hz mouse moved
    continuously gives about 625 per window.
  - `hout` with the same shape as `hin`, mostly in the 4–10 ms bin.
  - `lat_us` maximum of a few ms.
  - A large `merged` count, or `hout` shifted right of `hin`, would show
    delivery coalescing. A record that matches `hin` while the pointer
    still moves in steps would point to the game's own frame pacing
    instead.
- Optional: `vm_perf_sched`, the VM's run share, should drop by roughly
  the copy time.

## 7. Open points for the lead

- **Decision**: the new scheduling preference for the display worker.
  - It reuses fx-doswin3's bounded turn and costs the VM up to one frame
    copy per 10 ms; the replay shows about 9% CPU with full-frame
    copies.
  - The alternative that matches Windows 98 is to give a banked VBE
    full screen's window the adapter itself: map A0000h onto the LFB at
    `bank * 64 KiB` and remap on each 4F05h. That would remove the copy.
    It contradicts the war2vbe rule ("the window must never alias the
    borrowed aperture") and needs its own directive.
- No DOSBox-style rate cap: every report gets its call. A 500–1000 Hz
  gaming mouse would cost up to that many DOS/4GW callback round trips
  per second. Add a 5 ms floor only if `vm_perf_mouse` shows the cost
  on the T23.
- The windowed DOS Box's input path (desktop → `dosvm_input_event`) is
  unchanged. Only the guest-mouse guard reaches the windowed presenter.
- Record budget: `vm_perf_mouse` adds one row per 5 s window for the one
  focused VM with pointer activity. The fx-dosvideo row-count test
  (no pointer activity) is unchanged.
