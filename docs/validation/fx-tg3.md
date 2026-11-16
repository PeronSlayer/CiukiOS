# Telegram attachment association integration

The private client uses the existing authenticated native desktop session and
`DESK_V3_LAUNCH` envelope to request `shell-open` for an absolute file path.
Previously native v3 accepted browser/Win32 folder actions only; Files uses the
existing `open_path` service to resolve document associations.

[Microsoft's ShellExecute documentation](https://learn.microsoft.com/en-us/windows/win32/shell/launch)
describes the Open verb resolving the associated application. Reuse that service
for the authenticated `telegram` application identity. Keep the normal protocol
parser, session/window ownership checks and shutdown refusal. Do not introduce a
new public constant or grant arbitrary program-launch requests.

The G18 production-shell fixture checks an unrelated identity, a relative path,
a different command, the accepted document action and the shutdown refusal on
all five presenters. Private-client tests independently parse its outgoing v3
packet and exercise error replies. Final command results are recorded in the
ignored `build/codex/fx-tg3-report.md`; no QEMU or image qualification is claimed.
