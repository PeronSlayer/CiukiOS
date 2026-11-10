# fx-bc-unsandboxed: run the checks that the Codex sandbox could not run, and fix what they find

- **Written:** 2026-11-10 23:40 by the lead.
- **Base:** `wt/beta-img34it` at `663a9a415` or later. Each lane has its own worktree.
- **Why:**
  - Many inventory rows (`docs/design/os-feature-inventory.md`) remain "partial" only because their checks
    could not run in the Codex sandbox:
    - i386 execution died with SIGSYS (installers/uninstall, Win32 UI providers, Watcom `wmake`);
    - LeakSanitizer stopped at shutdown under ptrace;
    - Wine was denied sockets (the real WSH engine).
  - A Claude agent runs on the host without those limits. The owner wants a complete and working build by
    2026-11-13.
- **Method:**
  1. For each row, run every check the row says was blocked.
  2. Fix the real defects found, each with a regression that fails on the old code. Copy the behaviour of
     Windows 98 and of upstream (Wine, the Watcom tools), recording the sources.
  3. Update the row with the evidence: remove "blocked by sandbox" only when the check now passes.
  4. Do not weaken a gate; `detect_leaks=0` is no longer accepted where LSan can run.

## Lane `w32q` (worktree `../CiukiOS-wt-fx-bc-w32q`)

Rows CD-3, CD-8, CD-9, W32-3, W32-5 and MM-8:
- the i386/PE runtime fixtures and full-provider UI runtime;
- the original installer and uninstall execution fixtures (InstallShield, Wise, NSIS, IExpress and CAB/INF);
- the common dialogs and controls run through real PE clients.
- Evidence: `docs/validation/fx-bc-w32a.md`, `docs/validation/fx-bc-mm.md`.

## Lane `axq` (worktree `../CiukiOS-wt-fx-bc-axq`)

Rows AX-2, AX-3, AX-6, AX-8, AX-9, AX-12, AX-14 and AX-17, plus DOS-9 and CP-8:
- the leak-enabled harnesses that stopped at sandbox LSan shutdown;
- the real WSH engine/COM execution (Wine sockets);
- the current-source Watcom rebuild and the end-to-end `unified_binding.py` for DOS-9.
- Evidence: `docs/validation/fx-bc-ax.md`, `fx-bc-dos.md`, `fx-bc-cp.md`.

## For both lanes

- No QEMU, no image builds, no commits, no helper agents.
- Run long suites with `nice -n 19`; another Claude agent works on the network lane at the same time.
- Report in `build/codex/fx-bc-<lane>.md`: per row, what ran, what was fixed, and what still remains, with
  the reason.
