# Input ordering during window creation

Research and implementation contract for `docs/directives/fx-inputlat.md` (in git history).

Microsoft's [Keyboard Input Overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
describes delivery to the thread owning the focused window, with key edges
posted in order. [About Messages and Message Queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
describes queued input as FIFO. These API semantics apply here; the modern
documentation's ghost-window implementation is not a Windows 98 requirement.
Raymond Chen's Windows 95 implementation account,
[Windows 95's ticking death](https://devblogs.microsoft.com/oldnewthing/20090918-00/?p=16663),
also describes staging hardware input until the window manager is ready to
route it. This is historical Windows 9x
evidence, separate from modern NT implementation details.
The locally available Windows 98 Resource Kit describes HID class input queues
in `wrkc28_3.htm` and `wrkc30_3.htm`; it does not specify creation-time
keyboard routing, so it is not used as evidence for that detail.

Repository comparison and decisions:

- `desk_input` chooses the current desktop focus and `desk_queue` records the
  target. Native and v3 creation activate the window before its first DAMAGE.
  Keep this boundary: no interactive first-frame delay or timed replay.
  `scenario_hold` is restricted to scripted gate scenarios.
- The native transmit ring discards input when full and later sends RESYNC.
  Retain key edges in the existing lazily allocated transport overflow and
  keep all following packets behind them, including focus changes.
- USER32 retries a creating window's oldest deferred event by appending it
  to the tail. Leave an unready head in place and defer subsequent events
  for that thread behind it. Request RESULT packets must still complete
  synchronous creation calls.
- USER32's focused child refines only its own top-level recipient. A delayed
  packet addressed to another top-level window on the same thread must keep
  that recipient rather than follow the thread's new focus.
- Control Panel rebuilds call `du_release`, clearing physical modifier state
  even though keyboard focus has not left the window. Preserve that state
  across rebuilding its widgets; actual focus loss and RESYNC still release it.
- The DOS input proxy changes scheduler priority only. Native and Win32
  channel enqueue wakes receivers and carries focus/input priority hints.
  Activation packets can wait while desktop focus moves elsewhere; flushing
  separate client channels is not a global focus timeline. Grant the kernel
  FOCUS hint only when an activation names the desktop's current focus,
  avoiding a stale client taking scheduler focus during backlog delivery.
  Return scheduler focus to the shell with UNFOCUS only when the shell owns
  desktop focus now: old and new windows may share a receiving UI thread.
  No scheduler-policy or ABI changes are needed for these ordering fixes.

Host tests use production routing, parsers and UI dispatch with deterministic
input timestamps at 0, 50 and 200 ms. They are host evidence, not a measurement
of hardware latency. Exact results and remaining qualification belong in
`build/codex/fx-inputlat-report.md`.

## Lead decision (2026-10-29): bounded input queues at exhaustion

Input stays bounded, like the Windows 98 system and thread input queues, which also discard input when they are full. The limits are:
- the transport keeps 64 ring packets plus 64 overflow packets;
- USER32 keeps 256 deferred events.

At total exhaustion, native clients resynchronize (RESYNC), and v3 keeps its overflow rule. This round covers ordered delivery in normal use and in the prescribed bursts. No unlimited-input guarantee is made. The lead reran `test_window_model` and `test_user32` with LeakSanitizer enabled: both green.
