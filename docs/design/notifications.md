# Desktop notifications (fx-notify, design N1)

Owner decision 2026-11-09 17:07: the notification design N1 is approved;
the notification system becomes interactive and complete
(`docs/directives/fx-notify.md`). This document records the research, the
model CiukiOS implements and the decisions taken.

## 1. Sources

- freedesktop.org, *Desktop Notifications Specification*, version 1.2
  (28 October 2010): <https://specifications.freedesktop.org/notification/1.2/>,
  in particular the D-Bus protocol
  (<https://specifications.freedesktop.org/notification/1.2/protocol.html>),
  basic design (<https://specifications.freedesktop.org/notification/1.2/basic-design.html>),
  urgency levels (<https://specifications.freedesktop.org/notification/1.2/urgency-levels.html>)
  and categories (<https://specifications.freedesktop.org/notification/1.2/categories.html>).
  - `Notify(app_name, replaces_id, app_icon, summary, body, actions, hints,
    expire_timeout)` returns a nonzero id; a nonzero `replaces_id` replaces
    that notification atomically and the same id is returned.
  - `expire_timeout`: -1 the server's default, 0 never, otherwise
    milliseconds since display.
  - Actions are key/label pairs; "The default action (usually invoked by
    clicking the notification) should have a key named `default`."
  - Urgency 0 low, 1 normal, 2 critical; "Critical notifications should not
    automatically expire".
  - `CloseNotification(id)` closes it and emits `NotificationClosed`.
  - `ActionInvoked(id, action_key)`; `NotificationClosed(id, reason)` with
    reasons 1 expired, 2 dismissed by the user, 3 closed by a call to
    CloseNotification, 4 undefined/reserved.
  - Categories used here: `device`, `network`, `transfer.complete`.
- Microsoft, `NOTIFYICONDATA` (shellapi.h):
  <https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-notifyicondataa>.
  `NIF_INFO` shows a balloon, an empty `szInfo` removes it; `szInfoTitle`
  64 and `szInfo` 256 characters; `NIIF_NONE/INFO/WARNING/ERROR/USER`
  (0-4), `NIIF_NOSOUND` 0x10. `uTimeout` (Windows 2000/XP) is clamped by
  the system to 10-30 s. Remarks: "No more than one balloon notification at
  a time can be displayed for the taskbar. If an application attempts to
  display a notification when one is already being displayed, the new
  notification is queued [...] If the user does not appear to be using the
  computer, the system does not count this time toward the timeout."
- Microsoft, `Shell_NotifyIcon`:
  <https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicona>.
  Windows XP sends `NIN_BALLOONSHOW` when the balloon is shown (balloons are
  queued), `NIN_BALLOONHIDE` when it disappears for another reason (the
  icon is deleted), `NIN_BALLOONTIMEOUT` on timeout and
  `NIN_BALLOONUSERCLICK` when the user clicks it.
- Microsoft, `QUERY_USER_NOTIFICATION_STATE`:
  <https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ne-shellapi-query_user_notification_state>.
  `QUNS_BUSY` (a full-screen application or presentation settings) and
  `QUNS_RUNNING_D3D_FULL_SCREEN` are the states in which notifications are
  not shown.
- Wine `programs/explorer/systray.c` (master, read 2026-11-09): the same
  10 s/30 s clamp (`BALLOON_SHOW_MIN_TIMEOUT`, `BALLOON_SHOW_MAX_TIMEOUT`)
  and one balloon at a time (`show_next_balloon`).
- The owner's reference: an OpenIndiana/MATE notification (pale yellow
  panel, blue left band, icon, bold title, close cross, action button).
  Design inspiration only; the icons are the Tango set already in the
  image.
- The existing CiukiOS code (base `wt/beta-img34`): one notification slot
  (`struct sh_notification`, `desk_shell_notify`, `draw_notification`), a
  tray-anchored balloon with a 20 px vertical slide, any click elsewhere
  dismissing it, 8 s timeout; Win32 balloons queued in
  `program_balloons` and shown one at a time through the same slot; 38
  `desk_shell_notify`/`desk_shell_notify_error` call sites.

## 2. Model

`apps/desktop/notify_center.h` is the service: a pure state machine (no
I/O, no allocation, no clock reads), host-tested on its own.

- At most 4 notifications on screen, newest on top; the rest wait in a
  FIFO queue of 32. When the queue is full the oldest low-urgency one is
  dropped first, then the oldest normal one; critical ones are never
  dropped. A dropped notification is kept in the history and its sender
  gets `Closed(4)`.
- `replaces`: a live notification of the same sender with that token is
  updated in place (same id, same slot, no new entry animation, the timeout
  restarts). Shell sources use fixed tokens (volume, network cable,
  CiukiOS Update, power) so key repeats and cable flapping update one
  panel.
- Identical consecutive notifications (same sender, app, summary, body,
  icon, urgency) coalesce: the newest one counts the repeat and shows
  "Title (N)".
- Timeouts: -1 is 8 s (the previous CiukiOS value and the freedesktop
  servers' usual default), 0 never, otherwise 1 s - 600 s. Critical never
  expires (owner-approved N1, kept on 2026-11-21 when fx-areafix2 proposed
  the 10-30 s balloon clamp for every panel). Each panel counts its own
  time; the time does not run while the pointer is over that panel. Owner
  decision 2026-12-02 (upd13c): the time also runs while the desktop sees no
  input; the earlier pause after 30 s without input (Windows balloons do not
  count an absent user's time) kept CiukiGram panels on screen while he read
  without touching the mouse and during full-screen games, whose input does
  not reach the desktop. Win32 balloons keep their 10-30 s timeout. An
  expired panel stays in the history; a transient progress panel replaced
  by its result (ScanDisk) puts the result in the history, and the result
  gets the default timeout (the upd12j ScanDisk result inherited its
  progress panel's timeout 0 and stayed on screen for minutes).
- Close reasons are the freedesktop ones. Expired and dismissed
  notifications stay in the history (expired ones unread), as Windows 10
  keeps a closed toast in its notification centre; notifications withdrawn
  by their sender (`CloseNotification`) and notifications acted on leave it.
- History: the last 32 notifications of the session, in memory only.
  Entries of suppressed notifications keep their actions live; the shell's
  own actions are always live; a native sender's actions die with its
  notification (freedesktop: a closed id is invalid). Transient
  notifications (the volume level) are not kept.
- Do not disturb: while a full-screen program runs (a full-screen DOS VM,
  reported by the kernel memory status `fullscreen`, or the present lease
  of a full-screen Win32/OpenGL program, `v3_lease_state`), new
  notifications go straight to the history without popup or sound;
  critical notifications of system sources (`NC_F_SYSTEM`: battery
  critical, a rolled-back update) still appear. CiukiOS has no presentation
  mode, so there is no third state.
- Settings (`desktop.cfg`): `notify_show=0` (notifications off: everything
  goes to the history), `notify_sounds=0`, `notify_fullscreen=1` (show
  popups over full-screen programs) and `notify_mute=App|App` (up to 8
  applications whose notifications are dropped). Only values that differ
  from the defaults are written, and only when changed.

## 3. N1 rendering

`apps/desktop/shell_notify.h` draws the approved mockup
(`build/lead-scratch/notify-mockup/make.py`) with its metrics:

| Element | Value |
| --- | --- |
| Panel | 300 px wide (narrower screens: width - 16), cream #FFFBD6, 1 px #5A606E border |
| Height | 32 + 15 per body line + 30 with buttons (10 without), at least 62 px; body at most 6 lines, then an ellipsis |
| Band | 30 px, vertical gradient #6292D6 to #204C92, 1 px separator #466EAA at x = 30 |
| Icon | 32 px Tango icon at (14, 8), straddling the band edge |
| Title | bold 13 px #1A1A1A, top at y = 8 (baseline 20), x = 50, one line with an ellipsis |
| Body | regular 12 px #282828, top at y = 28 (baseline 39), 15 px pitch |
| Close | 7x7 two-pixel cross #606060 at (w - 16, 9), #202020 under the pointer; 18x18 hit box |
| Buttons | 0-2, right-aligned 10 px from the edge, 20 px high, radius 3, face #F4F4F0, edge #80848C, white highlight row; hover face white, pressed face #E0E0D8 with the label 1 px down, keyboard focus dotted |
| Shadow | black 35 %, offset 3 px, Gaussian blur sigma 2 (separable integer table) |
| Position | 8 px from the right edge, 6 px below the top bar, 8 px between panels |
| Motion | slide in from the right edge in 150 ms, out in 120 ms; none when the appearance turns menu animation off |

Fonts (lead decision, 2026-11-09): the panels use the desktop's own faces,
Inter 13 Bold (`DESK_FONT_TITLE`) for the title and Inter 12 (`DESK_FONT_UI`)
for the body and buttons, at the mockup's sizes and positions, instead of
the mockup's Liberation Sans, for consistency with the rest of the desktop
(every other surface renders the pinned compiled faces of `convert_fonts.py`).

Word wrap: the body is wrapped by whole words to the text column
(`NV_TEXT_W`, 238 px on a 300 px panel); wrapping and painting share that
width, so a wrapped line is painted whole. Only the sixth line of a longer
text ends in an ellipsis, and that line is wrapped again with room for it,
so it still ends on a whole word (a word wider than the column alone is cut
by characters). The lead's review of the first renders found line 1 of the
CiukiOS Update text painted as "...is rea…" because painting used 236 px
against the 238 px wrap; `notify_shell_test.c` pins that exact text.

High contrast (`access.contrast`) draws the panel in the theme's window,
ink and selection colours, without the shadow, and the buttons as theme
buttons.

Repaint: every change damages only the panel boxes concerned (old and new
position of a sliding panel, the stack column when the stack changes, the
tray icon when the unread count changes). There is no full-screen repaint;
`desk_shell_occluders` reports each panel and the history panel so window
copies and the cursor path keep working.

## 4. Interaction

- A click on the body invokes the default action (key `default`) and closes
  the notification (`Dismissed`); a click on the close cross dismisses it;
  a button invokes its action on release (pressed state while held).
- Clicks elsewhere no longer dismiss notifications (they stay until their
  timeout, the close cross or Esc), as freedesktop servers and Windows XP
  balloons behave. Menus and tray popups drawn over the stack keep their
  clicks.
- The pointer over a panel pauses its timeout and turns the cursor into
  the arrow; elsewhere the window's cursor is kept.
- Right click: "Don't show notifications from <app>" (saves the mute,
  disabled for critical system notifications), "Dismiss", "Notification
  Settings" (Control Panel `--panel=notifications`).
- Keys (lead decision after the independent review): a notification never
  takes a key from the focused program. It has the keyboard only after the
  user clicked into its panel (a press on a button, the close cross or a
  right click; a click on the body acts at once); the keyboard returns to
  the program when the pointer leaves the panel or the panel closes. With
  that focus, Tab moves among its buttons, Enter and Space invoke the
  focused one, Esc closes it; other keys still reach the program. With no
  window focused (the desktop itself), Esc closes the newest notification
  that is not critical, as before fx-notify.
- The tray "Notifications" icon shows the unread count as a small badge
  and in its tooltip; a click opens the history panel (time, app, summary,
  body, live actions, "Clear all"); a click on an entry invokes its default
  action (so a dismissed low-disk notice still reopens the Disk Cleanup
  prompt, which the tray icon did directly before), Esc or a click outside
  closes the panel.

## 5. Senders

- Shell (`desk_shell_notify`): the 38 existing call sites keep their
  signature and texts; the kind gives the application name, icon and
  default action (network: "Network Settings", removable media: the media
  list, volume: the volume popup, low resources: "Details", details: the
  message window). `desk_shell_notify_system` posts system sources with an
  urgency and one action; `desk_shell_notify_post` takes a full spec.
- Native (`DESK_NOTIFY`/`DESK_NOTIFY_EVENT`, protocol.h): v2 and v3
  clients send HEAD, SUMMARY, BODY chunks, ACTIONs and SHOW (or CLOSE);
  the desktop answers `ActionInvoked` (index, key) and `Closed(reason)`.
  libdeskui exposes `ciuki_notify()`, `ciuki_notify_close()` and the
  window's `notify_event` callback; `desk_notify_messages()` encodes a
  request for any client (NetSurf uses it on its v3 connection).
- Win32 (`Shell_NotifyIcon NIF_INFO`): the existing per-taskbar queue
  feeds one balloon at a time into the service, drawn in N1. The program
  receives `NIN_BALLOONSHOW` when it appears, `NIN_BALLOONUSERCLICK` for a
  click on the body, `NIN_BALLOONTIMEOUT` on timeout and `NIN_BALLOONHIDE`
  when it is closed otherwise (the close cross, the icon deleted, `szInfo`
  emptied), as before this change.

## 6. System sources wired

| Source | Notification | Action |
| --- | --- | --- |
| CiukiOS Update (state read once at the session start, `recovery.c`) | package staged; version applied (armed); rolled back (critical) | "Restart now" (orderly restart, programs may veto) |
| Network cable | connected / disconnected / adapter removed (one panel, replaced) | "Network Settings" |
| Dial-up / VPN (Control Panel, through `ciuki_notify`) | "Dial-up connected" when a dial reaches Connected | - (the body opens nothing) |
| Print spooler (`/System/printspool`, its notification channel) | "Document printed" when every copy is delivered, "Printing failed" once when a job fails for good | "Open Printer" (Printers on that queue, `--queue=N`) |
| Devices | "Driver missing" once a session for present PCI/USB sound or network devices without a driver (from the inventory the desktop reads for the Graphics notice); "Device installed" after a driver pack installs from Device Manager | "Device Manager" |
| Removable media, AutoPlay | inserted, ejected, unsafe removal, USB not recognized | the media list |
| Low resources | out of memory, low and full disk | "Details" (Disk Cleanup prompt) |
| Battery (Power Options alarms) | an alarm whose message window is off becomes "Battery low" (normal) or "Battery critical" (system critical, shown over full screen); with the message on, the Windows 98 alarm window stays | "Power Options" |
| NetSurf download | "Download complete" with "Open" and "Show in folder" when the modal Download Complete dialog cannot be shown | Files opens the file or its folder |
| Graphics, storage, workers, programs that did not start | as before, on the service | message window |

## 7. Settings page and remaining notes

- Control Panel > System > Notifications (`apps/control/notifications.inc`):
  Show notifications, Play a sound for warnings and errors, Do not disturb
  while a program runs full screen, and the list of applications whose
  notifications are hidden (filled by the notification's right-click "Don't
  show notifications from <app>") with "Show again". Each change merges only
  these keys into `desktop.cfg` through the panel's shared settings path and
  asks the desktop to reload, which applies them at once; opening the page or
  selecting a row writes nothing. `--panel=notifications` opens it.
- The print spooler talks over a one-way channel the desktop creates when it
  starts the spooler (`CIUKI_NOTIFY_FD`); its messages become shell
  notifications, so no desktop client slot is used and only "queue:N"
  actions are accepted.
- A package staged during a session (SSH `ciuki-update stage`) is reported
  at the next desktop start, not at once: the desktop does not poll the
  update state (no timer-driven work).
- NetSurf keeps its modal Download Complete dialog (the acceptance suite
  drives it by keys); the notification is posted when that dialog cannot
  open.

## 8. Identity, reserved names and quotas (independent review)

- The desktop names every program sender itself: a native program by the
  image the desktop launched (`desk_client.application`), a Win32 program
  by the module of its launch record (`desk_client.image`, the EXE file
  name). The name a program sends is only a display label, shown as
  "Label (identity)" in the history whenever they differ. Mutes (right
  click, Control Panel) store and match the identity, so renaming the label
  does not escape a mute.
- System names, icons and actions are reserved to the desktop and its
  SYSTEM services (the print spooler channel): the CiukiOS Update titles
  and "Restart now", the ciuki/system icons and the power, battery,
  network, device and print names, icons and action labels. A program that
  uses a reserved name is shown under its identity ("evilapp: CiukiOS
  Update"), loses a reserved icon, cannot claim system priority, and a
  program's "Restart now" (or another system action label) is refused with
  `Closed(4)`.
- Quotas: a program sender may have at most 4 live notifications (visible
  and queued) and 2 critical ones; programs together hold at most 3 of the
  4 panels and 24 of the 32 queue slots. The shell's notifications take the
  remaining panel and the 8 reserved slots first, may evict the oldest
  low-urgency program item, and are never dropped for a program's. Refused
  posts answer `Closed(4)`.
- Coalescing only joins posts with the same sender token and the same
  actions, so every program serial keeps its own notification (closing or
  acting on it reports that serial).
- The 120 ms exit animation is scheduled frame by frame (8 ms) like the
  entry, then the panel is removed.

## Acceleration diagnostics (fx-cxnoaccel)

The owner directive `docs/directives/fx-cxnoaccel.md` removes the desktop's
Graphics / 2D acceleration card for all three outcomes. Microsoft recommends
avoiding noisy notifications and reserving them for useful, actionable events:
[Windows app development best practices](https://learn.microsoft.com/en-us/windows/apps/get-started/best-practices#app-notifications).
This is supporting contemporary UX guidance, not evidence about Windows 98
behaviour; the directive specifies no external primary sources.

The repository previously posted a ten-second card from `accel_notice()`.
Retain its 500 ms inventory polling, 60 s pending/absent deadline, three-query
failure limit, 3 s ready-but-unused grace period, English result strings and
silent `no_driver` outcome. Replace the card with the existing stderr boot-log
channel, using `[desktop] graphics-acceleration <text>`. Latch a reported result
for the session and stop resetting the decision after runtime quarantine, so
there is at most one such record. Unresolved or suppressed outcomes still
finish without a result record. The hook sits before `accel_notice_text()`,
outside the latency test's extracted source range.

Missing-driver notifications retain their existing inventory filter and timing.
The `Graphics` catalogue entry remains used by the notification title/category
mapping in `shell_notify.h`; retain it. The splash's acceleration diagnostics
and Device Manager are unchanged. Host verification is recorded in
`build/codex/cxnoaccel-report.md`; display/hardware validation belongs to the lead.
