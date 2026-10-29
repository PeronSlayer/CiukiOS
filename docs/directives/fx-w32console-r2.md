# fx-w32console round 2: event-driven console, lead decisions

- **Written:** 2026-10-29 13:43 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-w32console`, branch `wt/fx-w32console`; round 1 is committed (`ae392f619`).
- **Input:** your round-1 report, section "Decisions needed".

## Lead decisions

1. **No polling.** The 20 ms control, 100 ms desktop, 500 ms cleanup and 1 s reaping timers are refused. fx-w32idle removed exactly this kind of periodic wake from the Win32 path, so that an idle desktop costs no CPU on the Pentium III targets.
   - Every console wait must block on the existing authenticated channels with their readiness notification, the same mechanism fx-w32idle uses for GUI threads (the w32srv-signalled wait).
   - Membership changes and process exit must arrive as events: the existing process-exit and channel-hangup notifications.
   - A test must show zero wake-ups of an idle console and of its control thread over a simulated 60 s, plus a bounded latency from a key press to `ReadConsoleInput`.
2. **DOS command line bridge: deferred to after the 1.0.0 beta.** In Windows 98, a Win32 console program started from an MS-DOS prompt ran in that DOS window, through the CONAGENT/WINOA386 bridge. That bridge between the CiukiDOS VM window and the Win32 console objects is recorded as a remaining gap in W32-6 and in the design note, with this decision. Programs started from the desktop, Run, shortcuts or a Win32 parent are in scope, as in round 1.
3. **Service model.** It is accepted as session-local over the existing authenticated channels, with no new kernel interface, provided item 1 holds.

## Scope

- Implement item 1.
- Record item 2 in the docs.
- Run the console tests and the Win32 and desktop modules you touched, sequentially with `nice -n 19`. Separate the sandbox LeakSanitizer failures from real ones; for each real failure in the broad runs, show whether it also fails on `main` (a pre-existing failure) or is new.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-w32console-r2-report.md`.
