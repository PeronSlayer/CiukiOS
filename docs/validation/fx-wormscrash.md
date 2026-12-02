# fx-wormscrash — keyboard loss must not cancel mouse capture

Research and implementation decision, 2026-12-02 (clock checked with `date`).
Directive: `docs/directives/fx-wormscrash.md`. Host evidence only.

## Diagnosis

Private evidence was read in place, never copied. Boot 106 (upd13b) starts
the match with a captured mouse route. The route ends after 50,659 ms with
one keyboard overrun, one resynchronisation and two forgotten keys; there is
no focus or display-lease change then. The following desktop records say
`route=covered`. Later a right-click activates the front-end dialog and
dispatches WM_RBUTTONDOWN to it, followed by the fault at wa.exe+0x1146e.

Static inspection identifies 0x411460 as an MFC message-map handler for
WM_RBUTTONDOWN (entry at 0x519338, signature 0x31), also called by the
derived handler at 0x433160. It is not a timer or sound notification. The
table at [0x712c80] is an array of 12-byte front-end sound entries:
filename, flags, sample wrapper. Offset 0x14c is entry 27's wrapper for
`fesfx\cantclickhere.wav`; wrapper+4 is the sample handle. The dynamic
exports at 0x712e1c/0x712e10 are DirectX2D's
`@_aeSampleSetCurPlayPos@8`/`@_aeSamplePlay@8`.

The null is intentional during a match: 0x483ebb calls the sample-table
destructor 0x489920, which destroys each sample and writes zero to its
wrapper slot, before creating Worms2 and calling SetCapture at 0x483fba.
0x484096 reloads the table after the match. Windows must keep clicks on
the captured game window while those front-end samples are absent.
Boot 84's +0x69c09 fault is the same absent front-end sample class, previously
caused by capture loss at a display change (see `fx-wormsupd12u.md`). Boot
32's +0x1f31 is integer division by zero, a different fault class.

The current driver sends INPUT_RESYNC after a keyboard's 00h/FFh error.
`apps/desktop/input.c` handles this as a possible console/input-domain change
and releases the pointer; USER's RESYNC also calls `u32_clear_input`, which
cancels capture and clip and signals input loss to DirectInput. A keyboard
error therefore reaches unrelated pointer state. The whole class includes
a corrupt keyboard byte, which also currently uses the global reset.

## Primary sources and decision

- [IBM, Keyboards (101- and 102-Key), October 1990](https://www.ardent-tool.com/docs/pdf/ibm_hitrc11.pdf),
  Commands to the System, Overrun: 00h/FFh reports keyboard detection or
  keyboard buffer loss. It does not report a mouse or input-domain change.
- Windows 98 Resource Kit, chapter 28, local read-only `wrkc28_8.htm`,
  “User”: device interrupts feed appropriate asynchronous input queues.
  `wrkc28_3.htm`, HID keyboard architecture: USB keyboard scan codes feed
  VKD/User alongside PS/2; held USB state must survive a PS/2-only error.
- [Microsoft, SetCapture](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)
  and [WM_RBUTTONDOWN](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-rbuttondown):
  capture selects the mouse-message recipient until released or lost.
- [Wine 10.0, server/queue.c, set_capture_window](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c#L3585):
  capture is thread-input state, separate from keyboard messages.
- [Linux 6.12, atkbd.c, ATKBD_RET_ERR](https://github.com/torvalds/linux/blob/v6.12/drivers/input/keyboard/atkbd.c#L460):
  counts the keyboard error and returns without changing pointer state.
  Its choice to leave keys held is not adopted: CiukiOS retains its existing
  recovery from potentially lost break codes.
- [Microsoft, GetKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeystate):
  toggle state follows messages read by the calling thread. The USER replay
  dequeues the keyboard records before checking Caps Lock.

Emit ordinary key-up records for keys held only by PS/2 after a keyboard
overrun or parity/timeout error. Preserve the decoded queue, mouse buttons,
capture, clip, lock toggles and USB-held keys. The next make becomes a new
press and a late break remains a duplicate. This uses the existing key ABI;
no new reset scope, public record or API is necessary. A mixed raw-FIFO cut,
an actual merged-queue overflow and console/security-domain changes retain
the existing global recovery because their loss is not keyboard-only.

This is an inference from the log counters plus the exact production reset
path, supported by deterministic host replay; it is not a Windows 98 trace
or hardware verification of this image. No game-specific checks or game
patches are appropriate.

## Implementation and class audit

`src/kernel/drivers/i8042.c` uses `keyboard_lost` for keyboard 00h/FFh
and non-AUX parity/timeout status. It clears the keyboard prefixes and
typematic text-fold state, removes PS/2 references, and calls the existing
`key_emit` release path only for keys without a USB reference. Ordinary
key-ups follow the decoded records and reach the DOS full-screen hook as
well as the desktop. Lock LEDs, native/USB mouse button state and mouse
packet decoding are untouched. The diagnostic `resync` counter still counts
keyboard recovery; it does not mean an INPUT_RESYNC record was emitted.

The audit of the consuming paths found no required production changes:

- `apps/desktop/input.c`: ordinary key-ups balance held keys without calling
  `desk_v3_pointer_release`; the global RESYNC branch retains its console,
  pointer and full-frame recovery.
- `sdk/win32/user32/input.c` and the DirectInput session: ordinary key-ups
  preserve capture, clipping and device acquisition; global RESYNC still
  balances keys and calls `u32_clear_input` for genuine stream/domain loss.
- `src/kernel/proc/lease_input.c`: keyboard releases stay on the desktop
  queue while the pointer route remains armed; the release counter now
  includes the synthetic keyboard key-up.
- The mixed raw-FIFO cut still discards its uncertain prefix, forgets PS/2
  holds and performs global recovery. Merged-queue exhaustion still enters
  `queue_resync` through `enqueue`. Secure/console domain changes retain
  their existing global recovery.

The authored regression exports the driver's decoded KEY/TEXT/BUTTON records
for 00h, FFh, parity and timeout, then feeds those same records to the existing
desktop and USER/DirectInput production fixtures. It checks a shared PS/2/USB
Ctrl, a USB-only A, a PS/2-only W, native middle and USB left mouse buttons,
Caps Lock, capture/clip/focus and the armed route. Exactly one W key-up is
delivered; a late break is a duplicate and the next make is fresh. A right
click reaches the game window rather than its old front end, and explicit
ReleaseCapture still sends WM_CAPTURECHANGED. A separate capacity case
checks a full queue with no held keys, two releases fitting the final slots,
and both release-overflow boundaries. Only actual overflow emits global
RESYNC. The existing raw-FIFO-loss case continues to require global recovery.

The fake keyboard now acknowledges LED commands through its IRQ, and the
desktop replay restores its fixture lease counters before other cases run.
No public ABI/SDK header or vendored library changes are needed.

## Host verification

All tests ran sequentially at `nice -n 19`, with ASan/UBSan and
`ASAN_OPTIONS=detect_leaks=0` under the owner's sandbox exception. H1 was
not executed. Commands are relative to the worktree; the report records
the exact log redirections as well as outside-sandbox rerun commands.

| Command | Exit | Evidence |
| --- | --- | --- |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1 python3 -m unittest tests.host.test_wormscrash -v` | 0 | Combined raw IRQ → desktop v3 → USER/DirectInput replay PASS (one test, 110.860 s); all four errors, capacity boundaries, existing desktop frame goldens and production session suite pass. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 build/host/wormscrash/i8042` | 0 | Full i8042 suite: 1,397,199 checks, zero failures, including the mixed-FIFO global recovery regression. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 build/host/wormscrash/i8042 power-resume` | 0 | PS/2 deep-sleep stop/reinit/generation and global recovery PASS. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 build/host/wormscrash/i8042 g12-settings` | 0 | Typematic policy, shared lock LEDs and invalid bounds PASS. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -m unittest tests.host.test_lease_input -v` | 0 | Both existing lease-input tests PASS; route stays armed across keyboard loss, synthetic key-up counted. |
| `nice -n 19 env ASAN_OPTIONS=detect_leaks=0 CIUKI_WORMSCRASH_WIRE="$PWD/build/host/wormscrash/keyboard-events.txt" python3 -m unittest tests.host.win32.input.test_input.InputTests.test_production_input_sessions -v` | 0 | Existing production USER session suite and four exported driver record streams PASS. |
| `git diff --check` | 0 | Tracked diff whitespace check PASS. |

The exported wire contains ten type/code/value records per error variant;
the consumers assign deterministic timestamps. This is replay through
production consumer code, not live transport or hardware evidence.
LeakSanitizer, the i386 H1 execution gate and the full-match trial below
remain for the lead. No design decision is pending.

## Required trial

On the lead's qualified image, complete a full match, repeatedly open and
use the weapon panel with right-click, move the camera and hold multiple
keys, with music enabled and disabled. A keyboard error may release affected
keys but must keep the game as mouse recipient, with no unsolicited
WM_CAPTURECHANGED or return to the front-end dialog. Also check leaving the
match restores front-end sounds, and Alt+Tab/explicit capture release still
works. Exact host evidence and outside-sandbox reruns are in
`build/codex/wormscrash-report.md`.
