# fx-cxkeys input review corrections

Scope: the five findings in `docs/directives/fx-cxkeys.md`; host evidence only.

## Sources and implementation decisions

- [Microsoft WM_KEYUP](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-keyup)
  routes a physical release to the current keyboard focus. [Wine 10.0 queue.c](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c)
  selects the focus in `find_hardware_message_window`. Track actual shell shortcut
  presses with the existing swallowed-chord records; focus-local `d->keys` and
  the historical `alt_used` flag cannot identify a consumed physical press.
- [Microsoft GetDeviceData](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417894(v=vs.85))
  promises the same unread records after DIGDD_PEEK. [Wine 10.0 device.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dinput/device.c)
  `queue_event` drops incoming records once overflow occurs, until a consuming
  read clears overflow. Adopt that policy for keys, mouse and joystick objects.
  Canceling presses, evicting samples and folding deltas into unread records
  violates peek stability. Immediate device state continues to update.
- [Microsoft return values](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416869(v=vs.85))
  defines DI_BUFFEROVERFLOW as successful truncated delivery (S_FALSE), whereas
  DIERR_INPUTLOST indicates lost device access. Remove the local promise that
  every buffered release survives overflow: three releases cannot fit into two
  records. Preserve the unread prefix and report overflow without losing
  acquisition. A consumer that needs current button state can use GetDeviceState.
  This supersedes the buffered-release guarantees in the fx-gamekeys,
  fx-phantomclick and fx-q3keys validation records. The host Quake-shaped
  consumer now explicitly reconciles state on overflow; this is not evidence
  that an unmodified Quake III executable does so.
- [Microsoft PeekMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
  permits window and message filters; skipping a queued key does not consume it.
  Keep metadata and pending characters for unread keys instead of overwriting
  the 32-entry key log or the 64-entry text buffer. Only positively identified,
  previously retrieved untranslated characters can be reclaimed as stale.
- [Microsoft KEYBDINPUT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-keybdinput)
  specifies VK_PACKET followed by its supplied character through TranslateMessage.
  Reserve metadata and character storage before accepting an injected key down;
  allocation failure must fail injection, never report acceptance while dropping
  another unread key's character.

No public ABI or SDK changes, vendored code or panic paths are required.
Exact test commands, results and outstanding integration work are recorded in
`build/codex/cxkeys-report.md`.

## Host evidence

- Desktop v3: all five tests pass, including physical releases to the new
  focus, consumed shortcut releases, the older stale-Alt checks and unchanged
  frame goldens.
- Production USER/input session: ASan/UBSan pass, including keyboard/mouse
  overflow prefixes, immediate state and zero allocations after USER thread
  teardown. Pending key/text storage is owned by the thread and freed on input
  clear or thread cleanup; rejected physical posts retire their own records.
- Production USER32 and OpenGL fixtures pass the filtered 33-key case, all
  129 accepted Unicode characters in order, failed initial allocations and
  growth, preservation of earlier accepted packets, and rejected-post cleanup.
  Public PE32 layout and DLL/import/export census also pass.
- Standalone DirectInput peek/release-overflow and joystick/PID fixtures pass
  under UBSan. Their ASan assertions reach PASS, but LeakSanitizer cannot
  finish because the sandbox denies its ptrace operation. The full USER32
  module has the same shutdown block in its layout producer and icon parser.
  Leak detection remains enabled in those tests.
- The authored input PE execution test is skipped because the baseline Linux
  i386 adapter receives SIGSYS in this sandbox. No QEMU, image build or
  hardware validation was performed.
