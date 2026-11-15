# fx-tg2 tray investigation

Primary references:

- [Microsoft taskbar creation notification](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar): recreate windows on the authenticated replacement connection and re-add notification icons after taskbar creation.
- [Shell_NotifyIcon](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicona): ADD, MODIFY and DELETE are distinct operations; legacy mouse callbacks include button release events.
- [Telegram Desktop tray implementation](https://github.com/telegramdesktop/tdesktop/blob/dev/Telegram/SourceFiles/tray.cpp): unread tooltip, focus-sensitive single-click action and suppression of the second click of a double click.
- [Telegram FAQ](https://telegram.org/faq): everyday messaging includes text, media, contacts, groups, channels and logout.

Repository comparison and implementation decisions:

The existing v3 adapter discarded the native toolkit's NOACTIVATE bit. Native v3 CREATE rejected that reserved owned-window bit, and desk_noactivate recognized only v2 owned slots. Extend the existing bit's validation to owned, nonmodal POPUP windows, without allocating a new opcode, constant or record. Reject the bit on unowned, modal and desktop windows. Preserve popup activation and rendering semantics for hidden tray owners. The client's hidden paint gate must leave popup damage intact.

The existing native recovery contract already provides ciuki_desktop_connect and SHELL_READY (protocol.h minor 1). Use that authenticated transport rather than PID discovery. Reuse the main backing surface, recreate its window registration and recreate owned surfaces on demand after reconnect, retain application/session state, and re-add the current tray bitmap and tooltip. Heartbeat ADD remains only a fallback for existing visible connections; hidden windows deliberately are not heartbeat-tracked.

The trial log records a successful connection and a later hidden window; it does not record tray pixels or popup contents. Its absence of an error is not rendering evidence. Production shell/presenter host assertions and the private client's UI tests provide the regression evidence; native input and hardware acceptance remain lead validation.

For basic message context, follow [messageReplyHeader](https://core.telegram.org/constructor/messageReplyHeader) and [messageFwdHeader](https://core.telegram.org/constructor/messageFwdHeader). The core already decodes reply IDs but the view drops them. Retain reply IDs in the view and show the loaded parent text or an explicit message-number fallback. Preserve forwarded attribution from the server, including privacy-protected names; never invent an original sender. Extend only the private client API, with cache layout fingerprint invalidation and callback-copy coverage.

Host evidence: the G18 production shell scenario reaches its success marker on all five presenters, including visible tray pixels, a nonactivating menu over a hidden owner, CONFIGURE parsing and rejection of invalid NOACTIVATE combinations. The private client reaches its full UI success markers in both languages, and its message-pump scenario passes authenticated-shell replacement, actual tray-surface visibility and worker-completion wakeup checks. Leak-enabled shell/UI/core/protocol invocations exit nonzero because LeakSanitizer cannot run under the sandbox's ptrace restriction; leak detection was not disabled. The unchanged message-pump runner defaults to leak detection off and exits zero with ASan/UBSan enabled. Exact commands, results, private distribution hashes and remaining features are in `build/codex/fx-tg2-report.md`. No native or hardware qualification is implied.
