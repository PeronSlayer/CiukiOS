# f7-bgqual: every 3D family qualifies on the background budgeted worker

- **Written:** 2026-10-29 21:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-f7-bgqual`, branch `wt/f7-bgqual` from `wt/integ10` (`89b9167d2`, with f7-30 round 2 merged).
- **Contract:** `docs/design/f7-3d-acceleration-contract.md`, the f7-20 amendment (restored in `3a0b18b94`), section B.1. Its rule: once f7-13 exists, a family's Q1–Q4 qualification runs on the f7-13 background budgeted worker, never synchronously inside the driver's `record()` hook.
  - Savage (f7-13) follows it.
  - VIA Unichrome (f7-30-r2: `src/kernel/drivers/video/unichrome/unichrome3d_owner.c`, idle-priority worker after the first desktop frame, 5 s total and 1.5 s per gate, page-backed scratch, a Q1 recheck after a mode switch) follows it too.
  - The f7-30-r2 report (`../CiukiOS-wt-f7-30/build/codex/f7-30-r2-report.md`) states that the other families still probe synchronously in the record hook.

## Scope

1. List every family on the unified harness with its 3D state:
   - Intel 810/815 and 830–865;
   - ATI Rage 128, Mach64 and Radeon R100/R200;
   - Matrox G;
   - 3dfx Voodoo;
   - SiS 300;
   - S3 ViRGE;
   - VMware SVGA3D;
   - Savage and VIA.

   For each one, record where its qualification runs today.
2. Move every synchronous qualification onto the f7-13 background worker, with the same budgets and records as Savage and VIA:
   - start after the first desktop frame;
   - presenter ownership per scene;
   - a time budget per gate and in total;
   - a clean refusal without quarantine on an overrun when the engine is restored;
   - the existing `3d=probe` token and marker handling.

   Software-only families (no hardware backend) need nothing beyond a recorded "no backend".
3. Mode independence: where a family caches its qualification per device and layout, re-admit after a mode switch with a short Q1 recheck, as Savage (f7-15) and VIA do. Otherwise record why that family stays current-mode only.
4. Remove any `kmalloc` scratch above the 2040-byte limit, using page-backed scratch as VIA does: round 1 of VIA could never allocate on a real kernel.
5. Host tests:
   - each moved family qualifies on the worker and not in `record()`;
   - budgets end a stalled gate cleanly;
   - a mode switch rechecks.

   Update the family design notes and the contract's family sections.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Register programming stays as it is: this is a scheduling and ownership change, not new hardware programming.
- Run sequentially, with `nice -n 19`:
  - `tests.host.test_render3d`;
  - `tests.host.win32.gl.test_gl`;
  - the per-family tests (`test_intel3d`, `test_i8103d`, `test_rage3d`, `test_sis3d`, `test_tdfx3d`, `test_virge3d`, `test_unichrome3d`, `test_savage_family` and the others you find);
  - `tests/host/test_display_driver_model.py`.
- Write the report to `build/codex/f7-bgqual-report.md`.
