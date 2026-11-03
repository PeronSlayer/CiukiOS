# fx-os-terminal: let interactive native programs and PAUSE read the keyboard

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-terminal`, branch `wt/fx-os-terminal` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 8, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 8: let interactive native programs and PAUSE read the keyboard

**Inventory rows:** AX-17. **Verified state:** substantive partial.

**Evidence:** `apps/terminal/native_commands.c:44` creates child pipes, but `:66` closes stdin as soon as the finite pre-supplied input is consumed; there is no interactive child input queue. `apps/terminal/script.c:411` prints PAUSE and returns immediately, with an explicit comment that no key is awaited. `tests/host/desktop/terminal_test.c:136` includes PAUSE in a batch, and `:302` tests finite native RUN output/exit status. `docs/design/accessories-completion.md:81` identifies the COMMAND.COM-style batch model; the initial no-RUN/no-pipe text in `terminal-contract.md:28` is superseded by the actual G27B implementation. No later inspected report closes interactive stdin or PAUSE. Windows registry CLI/hive work is excluded with fx-regrpc.

**Implement:** add foreground child input mode for native RUN, with line input, EOF and interruption; leave redirected/piped input finite and preserve backpressure. Suspend batch continuation at PAUSE until a real non-modifier key, with Ctrl+C/cancel handled consistently and GUI events still serviced. Do not expand RUN into the already separate DOS/Win32 console bridge.

**Windows behavior/source:** Resource Kit Ch. 25 “Using Applications” (`wrkc25_4.htm`) establishes command-line application use. Microsoft's [pause command](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/pause) describes the key-wait semantics; its current OS applicability is not evidence about NT versus Win9x process architecture. Use Ciuki's native process/pipe interfaces.

**Host tests:** a real native fixture that prompts, waits for keyboard input and echoes it; EOF, Ctrl+C, child exit before input, partial writes and resize/focus changes. A batch must visibly stop before its next side effect until an input event arrives. Extend terminal application/native fixtures with idle-work and descriptor-cleanup assertions.

**Size:** M. **Files/ownership:** `apps/terminal/native_commands.c`, `script.c`, `app.c`, `terminal.h`, `main.c`; `tests/host/desktop/terminal_test.c`, `terminal_native_test.c`, `test_terminal.py`.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-terminal-report.md`.
