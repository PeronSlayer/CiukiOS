# fx-accellost2: the owner stop of a charged, lost device still returns -EIO in six accelerator families

- **Written:** 2026-11-03 20:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accellost2`, branch `wt/fx-accellost2` from `wt/beta-img16` (`dbc67398e`).

## Evidence

**The rule to apply.** fx-accellost (`docs/validation/fx-accellost.md`) fixed the class on Savage. A refused accelerator stop used to leave the desktop unaccelerated, with a frozen hardware cursor, for the rest of the session. The Savage owner stop now returns 0 once the 2D engine is proven idle, even when the device is charged as lost, so a full-screen switch and the desktop restore proceed.

**Where it is still missing.** fx-3dquar (`docs/validation/fx-3dquar.md`, "Not done / follow-ups" in `build/codex/fx-3dquar-report.md` of the main tree) lists the families where the owner stop for a charged lost device still returns `-EIO`:
- radeon;
- matrox;
- sis;
- tdfx;
- unichrome;
- vmwaresvga.

On those cards, a DOS or Win32 full screen after a lost-device charge is refused (`continuation=windowed error=-5`), and the desktop stays at `caps=0 pointer=sw`.

rage128 has no qualified backend (`quarantine` is `leave`); include it only if the same path applies.

## Scope

1. **Apply the fx-accellost rule to each family.**
   - An owner stop that proves the 2D engine idle returns 0 and hides or parks the hardware cursor.
   - A stop that cannot prove idle keeps its errno, and the desktop falls back with the cursor sprite disabled, never left frozen on screen.

   Use each family's own idle proof and cursor registers from its documented sources: the vendor register references, the X.Org drivers, and the Linux DRM drivers already cited by each backend. Never invent register programming. Record the per-family sources in `docs/validation/fx-accellost2.md`.
2. **Audit the restore after the stop.** Desktop acceleration (`caps=`, `vram_rows=`, `pointer=hw`) must come back after the full screen ends, for each family.
3. **Tests** (`nice -n 19`):
   - per-family host tests for a charged lost device: idle proven gives stop 0 and the desktop re-accelerated; idle not proven gives errno, a fallback and the cursor disabled;
   - the display, desktop and render3d host suites;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-accellost2-report.md`.
