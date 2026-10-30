# fx-hiddencreate: a window created without WS_VISIBLE is never shown or focused until ShowWindow

- **Written:** 2026-10-30 11:06 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-hiddencreate`, branch `wt/fx-hiddencreate` from `wt/integ11b` (`f0b05b85f`).

## Evidence

acc-t23 on image `90e64163…` (the acceptance agent's report; serial logs in `/tmp/claude-1000/-home-peronslayer-Desktop-CiukiOS/88756c13-25ec-415c-b3bb-f5ae18059100/scratchpad/evidence`):
- **The protocol.** USER32 tells the desktop about a new top-level window at CreateWindow time. The V3 create message has no hidden state (`sdk/win32/user32/desktop.c:129-182`), so the desktop shows and focuses a window that the program has not shown yet.
- **acc-accounts** (run `2388c3fe`): CD Player's not-yet-visible window got focus. Alt+F4 went to it, and the case misread the result as closed.
- **acc-quake3:** the installer's per-shortcut titleless window is published shown and steals focus.

**Windows 98:** a window created without WS_VISIBLE is neither shown nor activated until ShowWindow or SetWindowPos with SWP_SHOWWINDOW. Message-only windows (HWND_MESSAGE) are never top-level or visible.

## Scope

1. **A hidden-at-create state.** Add it to `DESK_CREATE_WINDOW` and to the desktop's window model. Show and activate only on the documented calls. Never add hidden windows to the taskbar or the Alt+Tab list.
2. **Message-only windows.** Support HWND_MESSAGE parents as message-only.
3. **Audit the focus records** for the same class.
4. **ABI.** Keep the existing clients working: version the message if the ABI changes, add abi_layout rows, and regenerate the API reference.
5. **Tests:**
   - CreateWindow without WS_VISIBLE, then a delay, then ShowWindow: no focus change before the ShowWindow;
   - a message-only window is never listed;
   - the existing window-model tests.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - the user32 and desktop window-model tests;
  - `tests.host.desktop.test_v3`;
  - the ABI section;
  - `scripts/gen_api_reference.py --check`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-hiddencreate-report.md`.
