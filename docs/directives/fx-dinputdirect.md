# fx-dinputdirect — input goes straight to the full-screen game, as in Windows 98 (lead 2026-11-18)

Follows fx-q3perf4 (report: build/codex/fx-q3perf4-report.md, section 3). During a leased full-screen game the desktop
serves ~250 channel messages/s (one per mouse/keyboard event), because our DirectInput (`sdk/win32/input/directinput.c`)
and USER input for the game arrive through the desktop. In Windows 98, DirectInput reads the mouse/keyboard driver data
directly (VxD → DINPUT) and the shell is idle while an exclusive full-screen DirectX/GL application owns the display.

Required: while a process holds the display lease (exclusive full screen), the kernel delivers input events directly to that
process (its DirectInput devices and its USER queue), with no per-event desktop round trip; the desktop gets only what it must
(secure attention, the switch keys Alt+Tab/Ctrl+Alt+Del handling that already exists, lease revoke). Ordering, focus and
security rules stay as the input-grant and user-security contracts define (a game never receives input while the secure
console or another session owns the console; revoke returns input to the desktop at once). DOS full-screen sessions keep their
path. Research DirectInput 7/8 exclusive/foreground cooperative levels and Wine's dinput for semantics; record sources.
Tests: host tests through the real kernel input queue/grants with a leased game process (mouse deltas, buttons, keys, wheel),
showing zero desktop messages per event and correct revoke/return; existing input/lease/v3/user32/dinput suites green. Record
for the trial: `[desktop] lease … inputs=` near 0 during play, `[3d] cpu desktop_us=` far below 186 ms/s.
Limits: no QEMU, no image builds, no git commits. Report build/codex/fx-dinputdirect-report.md.
