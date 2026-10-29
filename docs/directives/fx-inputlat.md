# fx-inputlat: keystrokes right after a window opens are delayed or lost

- **Written:** 2026-10-29 21:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-inputlat`, branch `wt/fx-inputlat` from `wt/integ12`.

## Evidence

The lead's interactive QEMU session (KVM, image `d7f8127b…`) used keys sent through QMP after a program opened from Run:

- **Display Properties:** the first Ctrl+Tab, sent 10 s after `control --panel=display` launched, did nothing visible. A second Ctrl+Tab moved two tabs: the first was applied late, not lost. Later, a Tab followed 0.8 s afterwards by "h" left the focus on the Control Panel button and the "h" had no effect.
- **Shut Down:** Alt+M, sent 1.5 s after the dialog opened, did not select "Restart in MS-DOS mode" before Enter. Arrow keys with 2–3 s pauses worked.
- **Paint:** Alt+C, sent 8 s after `paint` launched, did nothing. The same keys a few seconds later opened the menu.
- **Media Player:** Alt+D and F10 opened nothing. A host test drives the real UI and its keyboard menus work (fx-shotfix1), so the failure is in delivery, not in the menu table.
- **Find People:** text typed into three fields with Tabs in between landed in the wrong fields when sent quickly. With one-second pauses it was right.

Windows 98 delivers keystrokes to the focused window's input queue in order. Typed-ahead input reaches the new window once it has the focus (the system's type-ahead), and nothing is applied out of order.

## Scope

1. Find, with host tests on the production desktop input path, how a key sent while a new window is being created, focused or painted its first frame is handled:
   - queued for the old focus;
   - deferred and replayed later;
   - dropped.

   Look at the input proxy and boost, the v2/v3 delivery rings, `u32_event` deferral for creating windows (fx-acc2-q3 changed PING handling there), Control Panel page rebuilds and the toolkit's focus on first show.
2. Make delivery ordered and type-ahead-correct:
   - keys pressed after a new top-level window becomes the focus go to that window in order, even before its first frame;
   - keys pressed before go to the previous focus;
   - no key is applied late out of order or dropped.
3. Host tests:
   - a scripted burst (launch, then keys at 0, 50 and 200 ms) reaches the new window in order for native, v3 and Win32 clients;
   - a modal dialog opened by a key receives the following keys.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`:
  - the desktop modules: `test_window_model`, `test_v3`, `test_desktop` and `test_deskui`;
  - `tests.host.win32.user32.test_user32`.
- Write the report to `build/codex/fx-inputlat-report.md`.
