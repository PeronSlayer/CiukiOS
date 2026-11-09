# fx-notify: interactive, complete notification system (design N1)

- **Written:** 2026-11-09 17:10 by the lead.
- **Owner decision (2026-11-09 17:07):** the notification design N1 is approved ("Va bene per le notifiche"); make the notification system interactive and complete.
- **Base:** `wt/beta-img34`. Lane worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-notify`.
- **Reference images:** `build/lead-scratch/notify-mockup/preview-n1-full.png` (1024x768 desktop) and `mockup-n1-zoom.png` (2x) in the main repository; the generator `make.py` next to them gives exact colours and metrics.
- **Research first, recorded in `docs/design/notifications.md`:** the freedesktop Desktop Notifications Specification 1.2 (Notify with app name, replaces id, icon, summary, body, actions, hints urgency, expire timeout; CloseNotification; ActionInvoked; NotificationClosed reasons expired/dismissed/closed-by-call/undefined), Windows 98/2000/XP notification-area balloons (`Shell_NotifyIcon` `NIF_INFO`, `NIIF_INFO/WARNING/ERROR/USER`, `NIN_BALLOONSHOW/HIDE/TIMEOUT/USERCLICK`, one balloon at a time per icon, queued, timeout limits 10-30 s, no timeout while the user is idle), the existing CiukiOS notification code (`apps/desktop/shell.c` `desk_shell_notify`, `draw_notification`, `program_balloon_*` in `shell_tray.h`, 38 call sites), the owner's reference (an OpenIndiana/MATE notification: pale yellow panel, blue left band, icon, bold title, close cross, action button). Design inspiration only: no third-party artwork; icons are the Tango set already in the image.

## Visual design (N1, approved)

- Panel: fill #FFFBD6; 1 px border #5A606E; soft drop shadow (black, about 35 % alpha, offset 3 px, blur 2 px).
- Left band: 30 px wide, vertical gradient #6292D6 (top) to #204C92 (bottom), 1 px separator #466EAA.
- Icon: 32 px Tango icon at (14, 8) inside the panel, straddling the band edge as in the mockup; urgency picks the default icon (dialog-information, dialog-warning, dialog-error) when the sender gives none.
- Title: Liberation Sans Bold 13 px #1A1A1A at x=50, y=8, one line, ellipsis when too long. Body: Liberation Sans 12 px #282828 at x=50 from y=28, wrapped, at most 6 lines then ellipsis. Close cross: 7x7 px, #606060 (#202020 on hover), top-right (inset 9 px).
- Action buttons (0-2): bottom-right, 20 px high, rounded 3 px, face #F4F4F0, border #80848C, Liberation Sans 11 px; pressed and keyboard-focus states drawn.
- Width 300 px (narrower screens: width - 16); height from the content (minimum 62 px).
- Position: top-right under the top bar (8 px from the right edge, 6 px below the bar); several notifications stack downward with 8 px gaps, newest at the top; at most 4 visible, the rest queued.
- Entry: slide in from the right edge over about 150 ms; exit: fade/slide 120 ms; respects the existing "reduce motion"/animation settings if present.

## Behaviour (interactive, complete)

1. **API.** One notification service in the desktop with:
   - a native client API: `ciuki_notify()` / `ciuki_notify_close()` in the SDK, carrying app name, replaces id, icon name, summary, body, up to 2 actions (id + label), urgency low/normal/critical, timeout (-1 default, 0 never), category; ActionInvoked and Closed(reason) events delivered back to the sending client on its desktop channel;
   - the Win32 path (`Shell_NotifyIcon` `NIF_INFO` balloons, already mapped by `program_balloon_*`) drawn with the same N1 style and the same queue, keeping the Win32 messages (`NIN_BALLOONSHOW`, `NIN_BALLOONUSERCLICK`, `NIN_BALLOONTIMEOUT`, `NIN_BALLOONHIDE`);
   - all existing `desk_shell_notify` call sites moved onto the service (same texts), with actions where they make sense.
2. **Interaction:** click on the body = default action (the first action, or the sender's "open" behaviour); close cross = dismissed; action buttons invoke their action; hovering pauses the timeout; right-click offers "Don't show notifications from <app>"; Escape closes the focused notification when it has focus; screen readers/high contrast follow the existing accessibility theme rules.
3. **Timeouts:** low and normal expire (default 8 s; the timeout pauses while the user is idle, as Windows does, and while the pointer is over it); critical stays until dismissed or acted on.
4. **Queue and replace:** replaces id updates in place (volume, download progress); identical consecutive notifications coalesce; queue bounded (for example 32) with oldest low-urgency dropped first.
5. **Do not disturb / full screen:** while a full-screen DOS game, a full-screen Win32/OpenGL program or a presentation runs, popups are not shown (no sound) and go to the history; critical ones are still shown when they concern the system (battery critical, update failure), as Windows suppresses balloons during full-screen applications.
6. **History (notification centre):** a tray icon/indicator with the count of unread notifications; clicking it opens a panel listing the last notifications (time, app, summary, body, actions still valid), with "Clear all"; history kept in memory for the session (no disk writes per notification; this repository just fixed timer-driven disk churn).
7. **Settings:** a Control Panel page (Notifications) with: show notifications on/off, sounds on/off, do-not-disturb in full screen on/off, per-application mute list; saved through the existing settings store only when changed.
8. **System sources to wire (with actions):** CiukiOS Update (package staged / applied / rolled back, action "Restart now"), network cable plugged/unplugged and dial-up connected, removable media inserted (existing AutoPlay), low/critical battery, print job finished/failed, NetSurf download complete ("Open", "Show in folder"), device installed/driver missing (opens the hardware dialog), disk almost full.

## Constraints and evidence

- No disk writes per notification; settings only on change.
- Rendering through the existing desktop compositor/damage paths; no full-screen repaints per frame; the cursor and window movement must stay smooth (no regression of the fx-t31 cursor work).
- UI copy in English; the Ciuki identity unchanged.
- Host tests that fail on the old code: layout and pixel checks of the N1 panel against the mockup metrics (band, border, icon position, title/body baselines, button geometry), stacking/queue/replace/coalesce, timeout pause on hover and idle, critical persistence, action and close events with reasons on the native channel, Win32 `NIN_*` messages, full-screen suppression and history, settings persistence only on change, call-site migration (every `desk_shell_notify` site still produces its text).
- Screenshots for the lead: host-rendered PNGs of one, two and four stacked notifications, an action hover/pressed state and the history panel, saved under `build/codex/fx-notify/`.
- No QEMU, no image builds, no commits (the lead runs QEMU and merges). Report `build/codex/fx-notify.md`.
