# fx-notify — interactive notification system in the N1 design

Written 2026-11-09 (directive `docs/directives/fx-notify.md`, owner decision
2026-11-09 17:07). Design and sources: `docs/design/notifications.md`.

## Defect class

The desktop had one notification slot (`struct sh_notification`): a second
notification replaced the first, any click anywhere dismissed it, it could
carry no buttons and report nothing back to a program, Win32 balloons
waited for the slot, nothing was kept once it closed, and nothing stopped
popups over full-screen programs. The fix replaces the slot with a service
(`apps/desktop/notify_center.h`), keeps `sh.notification` only as a mirror
of the newest live notification for the existing readers, and moves every
producer onto the service: the 38 shell call sites through the unchanged
`desk_shell_notify` signature, Win32 `Shell_NotifyIcon` balloons, native
programs (new `DESK_NOTIFY` protocol, libdeskui `ciuki_notify`, first used
by the Control Panel's dial-up "Dial-up connected"), NetSurf, CiukiOS Update
and the battery alarms.

## Decisions

1. Timeout -1 = 8 s, the previous CiukiOS value; critical never expires;
   Win32 keeps its 10-30 s clamp. Idle threshold 30 s without input.
2. Clicks outside a notification no longer dismiss it (freedesktop servers,
   Windows XP balloons); the existing transient replay test was updated
   accordingly (`transient_test.c`).
3. Body click acts on the press (as the old balloon did, and the release is
   consumed); the close cross and buttons act on the release, so they have
   a pressed state.
4. Win32 close-cross mapping unchanged: `NIN_BALLOONHIDE` (0x403), as
   CiukiOS sent before; body click `NIN_BALLOONUSERCLICK`, timeout
   `NIN_BALLOONTIMEOUT`, and no second message after a USERCLICK.
5. Fonts (lead decision): Inter 13 Bold / Inter 12, the desktop's compiled
   faces, at the mockup's sizes and positions instead of Liberation Sans.
   Body lines wrap by whole words at the same width they are painted
   (lead review: the first renders showed "...is rea…" on line 1).
6. NetSurf keeps the modal Download Complete dialog that `acc-t23`
   (`beta-download-*`) drives by keys; the notification is posted when that
   dialog cannot open. Replacing the dialog needs a lead decision and an
   acceptance update.
7. CiukiOS Update is read once at the session start (`recovery.c`), never
   polled.
8. Panel layouts (word wrap) are cached by content and screen width, so a
   tick while panels show measures no text (Pentium III budget, fx-t31).
9. No disk writes per notification: the history is in memory; the settings
   keys are written only when they differ from the defaults and only on a
   change (the right-click mute sets `want_save` once; posting writes
   nothing).

## Second round (lead review)

- Word wrap: one width (`NV_TEXT_W`) for wrapping and painting; only line 6
  ends in an ellipsis, on a whole word. Regression: `notify_shell_test.c`
  pins the exact CiukiOS Update text (lines rejoin to it, each fits, each
  line's pixels equal the line painted alone) and a seven-line text.
- Control Panel > Notifications (`apps/control/notifications.inc`,
  `control_test.c` `notifications_page`): the keys, saves only on change
  with a live reload, "Show again" removes right-click mutes.
- Print spooler: `cp_job_outcome` (libprint) → `spool_notify.c` →
  the desktop's spooler channel → "Document printed"/"Printing failed",
  "Open Printer" = Printers `--queue=N`; driver missing at session start
  and "Device installed" from Device Manager, both opening Device Manager.

## Third round (independent review)

- Keys: only a panel the user clicked into takes Tab/Enter/Space/Esc; the
  pointer leaving or the panel closing returns them. Regression
  (`notify_shell_test.c`): with a native program focused and the pointer
  over a panel, Tab, Enter, Space, Esc, letters and Backspace all reach the
  program and the panel stays.
- Identity: spoofed "CiukiOS Update" with "Restart now" refused (Closed 4);
  without the action shown as "evilapp: CiukiOS Update" without the update
  icon; a mute on "evilapp" holds after the program renames its label.
- Flooding: `notify_center_test.c` posts 36 critical program notifications
  (12 senders, 2 critical each accepted, the rest refused and told), then
  "Battery critical" is on screen; one sender is held to 4.
- Coalescing never across serials; exit frames scheduled every 8 ms.
- `tests/host/abi_layout_test.c`: `du_window` 5396 with `notify_event` and
  `notify_serial` rows; rows for `ciuki_notification`,
  `ciuki_notify_event`, `desk_notify_request`; `scripts/test/host_abi_tests.sh` passes.
- `test_kernel_latency` (accel notice slice): `desk_shell_notify_timed` and
  `desk_shell_notify_devices` keep the slice self-contained.

## Host evidence

Run at `nice -n 19` in `/home/peronslayer/Desktop/CiukiOS-wt-fx-notify`:

- `tests/host/desktop/test_notify.py` (new):
  - `notify_center_test.c`, 9 cases: stacking, FIFO queue and promotion
    after the exit animation; hover and idle pauses; critical and timeout 0;
    CloseNotification/dismiss reasons; ActionInvoked then Closed; replace in
    place and coalescing; the 32-entry queue dropping the oldest low-urgency
    entry; full-screen suppression into the history with live actions and
    system critical shown; mutes, notifications off, Clear all; the CiukiOS
    Update mapping.
  - `notify_shell_test.c` on the production shell, 8 cases: N1 pixels and
    metrics (border, band gradient ends, separator, icon area, title and
    body rows, close cross, button edges, highlight and face, panel 300 px
    at 8/6 px, heights 32 + 15n + 30), hover/pressed states and "Restart
    now", four stacked panels 8 px apart with two queued, idle and critical
    timeouts, the native channel (ActionInvoked with index/key and
    "default", Closed expired/dismissed/by call, replaces in place, Tab and
    Enter), Win32 NIN_BALLOONSHOW/USERCLICK/TIMEOUT with one balloon at a
    time, full-screen suppression without sound, the unread badge and the
    history panel, the right-click mute saved once and later posts dropped.
  - call-site texts: the 38+ `desk_shell_notify` sites and their literals.
- The existing replay tests updated for the intended behaviour changes:
  `transient_test.c` (clicks elsewhere keep a notification; time to slide
  in before a click), `accel_test.c` (horizontal slide), `desktop_test.c`
  (the arrow cursor only over a panel), pixel goldens re-recorded where the
  frames contain notifications (see the lane report).

Review PNGs: `build/codex/fx-notify/` (`notify-one`, `notify-two`,
`notify-four`, `notify-hover`, `notify-pressed`, `notify-focus`,
`notify-native`, `notify-badge`, `notify-history`, each with a 2x crop).

## QEMU and hardware evidence still needed

The lead runs these; records to look for on the serial line and in the boot
log:

- Every notification still logs `[desktop] notify icon=... title="..."
  text="..."` when posted and `[desktop] notify-closed ...` when it closes
  (expired, dismissed, acted on or withdrawn).
- `acc-t23` items that check notification text keep matching (unchanged
  texts and records).
- A Win32 tray program with balloons (`Shell_NotifyIcon NIF_INFO`): the
  balloon in N1 style, `NIN_BALLOONSHOW` then `NIN_BALLOONTIMEOUT` after
  its 10-30 s.
- NetSurf `beta-download-*`: `[netsurf] download event=saved` followed by
  the Download Complete dialog as before; `[netsurf] download event=notify
  serial=N` only when that dialog could not open.
- A staged CiukiOS Update (`ciuki-update stage`) followed by a desktop
  restart: the "CiukiOS Update" notification with "Restart now"; after the
  apply boot, "CiukiOS was updated".
- Cursor and window movement smoothness with notifications sliding in
  (fx-t31): no full-screen damage; the panels repaint their own boxes only.
