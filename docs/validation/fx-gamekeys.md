# fx-gamekeys: keyboard in full-screen games, stuck keys and runaway repeat

Directive: `docs/directives/fx-gamekeys.md` (owner report 2026-11-20 on upd12h, identity a71d0ddb,
Quake III: the keyboard often freezes, then keys start repeating by themselves). Host evidence only;
the T23 confirmation is the lead's.

## What the trial log shows (read in place, nothing copied)

The upd12h capture (`legacy/local/physical/unknown/net/`, boot 36):

| Record | Count | Meaning |
| --- | --- | --- |
| `[input] devices ... source=usb` / `[usb] hid keyboard attached` | 1 USB keyboard interface (Logitech receiver 046d:c52b) besides the PS/2 keyboard | both producers were live; either may have been in use |
| `[input] lease route=armed holder=90 relative=1 clip=1` ... `disarmed reason=revoke delivered=17325 lost=0` | 1 Quake III lease | the mouse used the kernel route without loss; keys keep the desktop path (`proc/lease_input.c`) |
| `[desktop] lease window ... inputs=N` during that lease | 56 windows of about 2 s | the desktop relayed keyboard records only (the mouse went through the kernel route); peaks of 120 records in 2 s are a held key's autorepeat, KEY plus TEXT, at the fastest rate |
| `[input] ps2 resync`, `[input] usb drop`, `[usb] hid recovery`, `client_drop`, `dinput.dll!buffer-overflow` | 0 | no device loss, no transport drop record, no DirectInput overflow note |
| `[kernel] smi_coincide` | 38 | the T23's periodic firmware SMIs (about 2 ms) |

No keyboard statistic existed, so the log cannot say which stage lost the release. The audit below
finds every stage that could, and the per-lease records added here make the next T23 log say it.

## Root cause

A held key autorepeats 30 times a second at the default (fastest) rate, and every autorepeat was two
records on every hop (KEY value 2 plus its TEXT). Each hop between the device and the program is a
bounded buffer, and the game reads its hop only between frames: Quake III renders in software on the
T23 (game thread 520-640 ms/s) and does not pump its window messages at all during a level load or a
`vid_restart`. While it does not read:

1. **The desktop's per-client transport** (`apps/desktop/client.c`, `v3_hold`): 64 transmit slots
   and 64 overflow slots. With the key held, about 128 autorepeat records filled them in about two
   seconds; the fx-phantomclick rule only lets *motion* give way, and a queue made of key records
   discarded the newest message, which was the key's release, and for a v3 (Win32) client nothing
   repaired it. The game then read a burst of stale autorepeats (the "freeze" followed by a burst)
   and never got the WM_KEYUP: the key stayed held and kept "repeating by itself" (Quake III: the
   `+forward` style binding stays on, the console prints the character on every repeat).
2. **USER's deferred event queue** (`sdk/win32/user32/desktop.c`): 256 events per thread while a
   window is being created or earlier input waits; the 257th event was refused, a release included.
3. **DirectInput's keyboard buffer** (`sdk/win32/input/directinput.c`, `data()`): a full buffer kept
   the oldest records and discarded the newest, a release included (Wine 10.0
   `dlls/dinput/device.c` `queue_event` does the same); a game reading buffered keyboard data kept
   the key down.
4. **The kernel's merged queue** (`src/kernel/drivers/i8042.c`): 256 records. A desktop starved by
   the game filled it with autorepeat pairs; the capacity RESYNC then released every key (no stuck
   key, but a held movement key stopped) and the repeats queued before it reached the program as a
   burst after the stall.
5. **USB software typematic** (`src/kernel/usb/usb_hid.c`): the controller keeps polling the armed
   interrupt transfer while the CPU is busy; the first late service turn found the release report
   completed but still retiring (`pipe_state` 2, `usb_interrupt.c`) and sent one more autorepeat of
   the key the user had already released.
6. **PS/2 overrun and lost bytes**: the set-2 overrun code 00h (FFh in set 1) was counted as an
   unknown byte only; a corrupt byte or the raw FIFO cut released the consumers (fx-dukekeys) but the
   queue kept the key down, so a key still held came back as an autorepeat, which the DOS VM's
   keyboard drops for a key it has released (`vm/dosvm_kbd.c` `dosvm_kbd_event`).

## Reference behaviour and sources

- Microsoft, "About Keyboard Input", Keystroke Message Flags, Repeat Count
  (learn.microsoft.com/windows/win32/inputdev/about-keyboard-input): when the keyboard generates
  WM_KEYDOWN faster than the application processes them, the system combines them into a single
  key-down message and increments its repeat count instead of filling the queue; WM_CHAR from
  TranslateMessage carries the same lParam. Bit 30 is the previous key state, bit 31 the transition.
- Wine 10.0 `server/queue.c` `queue_keyboard_message`: autorepeat stops when the repeating key is
  released; Wine does not coalesce (its count is always 1). Wine 10.0 `dlls/dinput/device.c`
  `queue_event`: a full device buffer drops the newest record and sets the overflow flag.
- Linux v6.12 `drivers/input/input.c`: `input_repeat_key` repeats only while the key is still held;
  `input_pass_values` stops autorepeat on a release; `input_dev_release_keys` releases every held
  key when a device goes away or is reset ("so that handlers are not left with stuck keys").
- Linux v6.12 `drivers/input/keyboard/atkbd.c`: `ATKBD_RET_ERR` (0xff) is only counted in
  `err_count` (no key release); typematic rate/delay via `ATKBD_CMD_SETREP` 0xF3 with the period and
  delay tables, as CiukiOS's `typematic_interval` already encodes.
- IBM keyboard technical reference (scan code sets): overrun / key detection error is 00h in sets 2
  and 3, FFh in set 1; the keyboard's typematic repeats the last key pressed until it is released.
- Windows 98 Resource Kit (`build/rskt`, Appendix H, Accessibility): repeat delay and rate are the
  Control Panel Keyboard settings, overridden by RepeatKeys; no further keyboard-queue detail.

## Decisions

1. **Fold unread autorepeats, Windows style.** An autorepeat whose key's previous autorepeat is
   still the newest unread record raises that record's count instead of being queued, in the kernel
   queue (`struct input_event.repeats`, published as `ciuki_input_event.value2` of a KEY value 2,
   abi.h comment), in the desktop transport per window (`key_fold`), and in USER's deferred queue.
   The folded autorepeat's TEXT is not queued (the count carries it). USER puts the count in
   WM_KEYDOWN's bits 0-15 (1 + value2, at most 0xFFFF); WM_CHAR carries the same lParam. Presses and
   releases are never folded; an autorepeat behind another key's record is not folded. A reader
   that keeps up sees every autorepeat as before.
2. **A key-up is never the message given up.** The desktop transport lets a key state edge take the
   slot of the oldest unread autorepeat or TEXT; if only edges wait, the window is owed a RESYNC
   (sent by `desk_flush` once the overflow drains). USER answers a RESYNC by posting WM_KEYUP for
   every key it delivered as down (and DirectInput gets the releases) before clearing its state.
   USER's deferred queue keeps a 64-event reserve for presses, releases and RESYNC.
3. **DirectInput keyboard buffer keeps releases** (pair cancel when the press is unread, else a
   complete unread tap, else the newest unread press gives way); a stream reset appends releases to
   an acquired background keyboard instead of wiping its buffer.
4. **USB typematic waits for a retiring report** before repeating.
5. **PS/2 overrun (00h/FFh) releases**: a RESYNC follows the queued events; keys held only by the
   PS/2 device are forgotten after any lost byte (overrun, corrupt byte, raw FIFO cut), so a key
   still down comes back as a fresh press; USB references are kept.
6. **Release on focus/lease change** already exists (desktop `release()` on every focus change,
   DOS `dosvm_kbd_release`); it is now counted.

The protocol validator (`apps/desktop/protocol.c`) accepts value2 1..0xFFFE on a KEY autorepeat only;
the windowed DOS box clears it before `CIUKI_DOSVM_INPUT` (the guest keyboard has no repeat count).

## Statistics for the T23 log (one or two lines per lease)

- Kernel, after `[input] lease route=disarmed ...`:
  `[input] lease keys holder=<pid> presses=N releases=N repeats=N coalesced=N held=N overruns=N
  resyncs=N overflow=N forgotten=N` (key edges and autorepeats during the lease, autorepeats folded
  for a late desktop, keys still physically down at the end, keyboard bytes or queue records lost).
- Desktop, when the lease is retired: `[desktop] lease keys pid=<pid> folded=N evicted=N resynced=N
  released=N` (autorepeats folded for the game, unread repeats/characters given up for an edge,
  RESYNCs owed for an edge that could not be kept, key-ups synthesised for the focus).
- DirectInput, once per device: `dinput.dll!buffer-overflow-key-release-paired` / `-kept`.

A fixed run shows `folded` > 0 when the game stalled with a key held, `evicted` and `resynced`
normally 0, and no key held after the user let go.

## DOS and desktop paths (directive item 5)

| Path | Result |
| --- | --- |
| DOS full screen (kernel hook before the queue, `dosvm_fullscreen_input`) | unchanged delivery: device typematic makes reach the VM one by one, before any folding; the VM's 8042 keeps a release reserve (`KBD_RELEASE_RESERVE`); RESYNC releases the VM's keys (`dosvm_kbd_release`); new: after a lost byte or overrun a still-held key returns as a press instead of a dropped repeat |
| Windowed DOS box (desktop transport, `apps/dosbox`) | folding and the edge guarantees apply; the repeat count is cleared before the kernel call (one guest make per folded record) |
| Desktop shell and native programs (libdeskui) | folding only when the client is behind; protocol accepts the count; key-ups never lost |
| Focus change / lease revoke | desktop `release()` sends the key-ups to the old focus; DirectInput clears or marks lost per cooperative level |

## Host tests

See `build/codex/gamekeys-report.md` for the commands and exit codes: i8042 (folding, live reader,
other keys, SMI-like stalls with split E0/F0 prefixes, overrun 00h/FFh, corrupt byte, USB-held key),
lease (key held across revoke, folded repeats, overrun, per-lease record), USB (no repeat of a key
released during a host stall, UHCI and OHCI), desktop v3 (stalled game: one counted repeat and the
release; edge evicts a character; owed RESYNC), USER/DirectInput (repeat count in WM_KEYDOWN and
WM_CHAR, USER deferred queue folding and release reserve, RESYNC key-ups and DirectInput releases,
full keyboard buffer keeps every release).

## Remaining gaps

- A keyboard BAT (AAh, device self-reset) is still an unknown byte: no release and no typematic or
  LED re-programming afterwards.
- T23 evidence is pending.
