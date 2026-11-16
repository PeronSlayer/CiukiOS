# fx-tgtray3 popup lifetime validation

Research checked before implementation:

- [Microsoft TrackPopupMenu](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-trackpopupmenu): selection returns a command; cancellation returns zero. Notification icon menus must support outside-click dismissal. Ending a menu is separate from ending its owner program.
- [Microsoft DestroyWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow): destroying an owner destroys its owned windows. Destroying an owned popup does not imply destruction of its owner.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc25_3.htm`, “Customizing the New Shortcut Menu”: shortcut menus dispatch the selected object's action. This is shell behavior, not an application shutdown operation.

Repository comparison: the desktop's v3 session close request carries an eight-byte reason/flags payload; the toolkit's v2 close request has no payload. Telegram's private adapter currently copies the payload unchanged. The v2 parser correctly rejects that packet. Tests must cross the adapter and toolkit event loop, including desktop replies after the popup closes; rendering a menu alone cannot validate its lifetime.

Keep protocol validation and sender authentication strict. Translate supported events explicitly; do not reinterpret normal popup completion as a lost desktop connection. No ABI changes or new menu timeout policy are required.

Additional audit decisions:

- [Linux/POSIX poll documentation](https://man7.org/linux/man-pages/man2/poll.2.html) identifies interrupted waits and temporary resource exhaustion (`EAGAIN`, `ENOMEM`). Retry these without closing the window. A failed resize allocation retains its previous surface and proposal for retry on a later event.
- [Descriptor duplication](https://man7.org/linux/man-pages/man2/dup.2.html) retains an independent reference to the same backing allocation. An owned-window CREATE queued under channel backpressure needs its own retained descriptor: dismissing the local popup must not invalidate an attachment still in the transmit FIFO. Release that reference on successful send or window destruction.
- The desktop's existing no-activation style deliberately preserves foreground focus. When an open popup's owner is not focused, Esc must cancel popup capture directly; otherwise the key goes to an unrelated window or the shell. Focused owners keep their existing cascade-level Esc handling.

## Class audit

| User | Implementation and conclusion |
| --- | --- |
| External notification-area menus | v3 desktop events cross a private v3/v2 adapter. Strip the session close reason/flags when translating CLOSE_REQUEST. Keep sender, packet and generation checks. |
| Toolkit menus, combo lists, tooltips, owned dialogs and tool windows | All use `owned_create`/`owned_close`. Their queued CREATE now retains a close-on-exec descriptor until send/discard; local dismissal can release its own mapping immediately. Late replies continue to be routed by the owned-window number and ignored after closure. |
| Volume and network tray popups | `apps/desktop/shell.c` owns these internally. Outside clicks and Esc clear their open flags and invalidate their rectangles; no desktop channel or application loop is closed. |
| Language indicator | The indicator's click cycles the keyboard layout through `desk_layout_select`; it does not tear down a toolkit popup or connection. |
| Files context menus | `apps/files/app.c` uses `du_popup`; `apps/files/files.c` runs the shared toolkit loop. The owned-window descriptor and temporary-error changes therefore cover Files too. |

## Host evidence

The two-process fixture uses the production desktop, input routing and toolkit, with Unix sequenced-packet channels, descriptor passing and shared file-backed surfaces. The generic toolkit test injects a tray callback's menu opening; the private real-UI test additionally registers the icon and right-clicks the production notification area. Both drain real close/configure/result traffic after dismissal.

Temporarily removing only the adapter's CLOSE_REQUEST payload translation reproduces `du_window_turn() == -1`, `window.error == EIO` on outside dismissal in English and Italian. Selection of Open, Mute, Unmute and Quit does not independently reproduce EIO in this host sequence; Quit explicitly calls the application's quit callback. With the translation restored, all seven private scenarios complete with the owner alive and exactly one deliberate quit callback.

The implementation has no automatic menu expiry. The timeout scenario advances the fixture's monotonic clock by sixty seconds while servicing heartbeats, asserts the menu and owner remain usable, and then dismisses the menu. No new expiry policy was introduced.

The requested report under `build/codex/fx-tgtray3-report.md` records exact commands and final results. LeakSanitizer remains enabled in the new and private tests; this sandbox refuses its exit-time ptrace scan, so functional PASS records do not constitute a green leak-sanitized test run. Lead reruns outside the sandbox remain necessary.
