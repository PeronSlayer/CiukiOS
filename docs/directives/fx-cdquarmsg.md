# fx-cdquarmsg: a quarantined optical drive is reported as "Disc ejected"

- **Written:** 2026-11-03 20:55 by the lead. Implementer: Codex `gpt-6-luna`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-cdquarmsg`, branch `wt/fx-cdquarmsg` from `wt/beta-img16` (`dbc67398e`).

## Evidence

fx-hlautorun (`build/codex/fx-hlautorun-report.md` in the main tree, "Residuals") notes the problem. When the storage layer quarantines an optical drive's transport (a drive that stops answering), the desktop shows the same notice as a user eject.

The notice comes from `apps/desktop/shell.c` line 1722, which picks `optical ? "Disc ejected" : …`. The comment in `apps/desktop/shell.h` line 228 says the same.

The user then believes the disc was ejected, when the drive has actually failed.

## Scope

1. **Distinguish a user or media eject from a transport quarantine or device failure** for optical drives, in the same way the USB branch already distinguishes safe removal from removal without it.
   - The storage removal event must carry the reason, if it does not already. Check `src/kernel` storage and the desktop's volume event path.
   - The notice for a failed drive reads, for example, "CD drive stopped responding", with the drive letter.
   - The USB quarantine case needs its own notice, not "Removed without safe removal".
2. **Tests** (`nice -n 19`): desktop host tests for each removal reason, optical and USB.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-cdquarmsg-report.md`. Keep the change small.
