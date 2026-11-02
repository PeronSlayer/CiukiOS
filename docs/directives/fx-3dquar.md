# fx-3dquar: every 3D backend charges its 2D engine for any 3D failure

- **Written:** 2026-11-02 22:15 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-3dquar`, branch `wt/fx-3dquar` from `wt/fx-savage3d2` (`c2a51507c`).

## Evidence

On real hardware the Savage 3D probe failure quarantined the 2D Savage acceleration: `[accel] summary accelerated=0 reason=render3d_fault`.

fx-savage3d2 (`docs/validation/fx-savage3d2.md`, `build/codex/fx-savage3d2-report.md`) fixed this for the Savage:
- each job restores exactly what it changed;
- 2D is charged only when a failure is not contained, that is a register left changed, a guard page overwritten, or no idle proof;
- a contained qualification failure gives `result=refused` with 2D kept and the marker cleared.

Its audit found the same defect in the other ten 3D backends: vmwaresvga, unichrome, sis, intel, i810, virge, tdfx, matrox, mach64 and radeon. Their `quarantine()` charges the 2D engine on every 3D failure.

## Scope

1. **Apply the Savage rule to each of the ten backends:**
   - restore accounting per job, with exactly what the job changed, from that backend's documented registers;
   - the contained / uncontained decision;
   - `result=refused` with 2D kept;
   - a retained marker only when uncontained;
   - the same `contained=` / `accel2d=` result fields.

   Where a backend lacks an idle proof or a restore path, treat its failures as uncontained and say so in the doc. Do not invent register programming: use the backend's existing documented sequences and the driver pack.
2. **Factor shared logic** into the render3d core where the backends share it, without changing the Savage behaviour that fx-savage3d2 tests.
3. **Tests** (`nice -n 19`). For each backend, add a host test with:
   - a contained failure: 2D kept, marker cleared;
   - an uncontained failure: 2D quarantined, marker kept.

   Then run:
   - `tests/host/test_render3d.py`;
   - the per-family 3D tests (`test_radeon3d.py`, `test_tdfx3d_gl.py` and the others);
   - `scripts/test/host_kernel_tests.sh`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-3dquar-report.md`.
