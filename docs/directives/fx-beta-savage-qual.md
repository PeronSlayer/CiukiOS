# fx-beta-savage-qual: Playable Savage hardware OpenGL

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-savage-qual`, branch `wt/fx-beta-savage-qual` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 13, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 13: Establish playable Savage hardware OpenGL

**Blocks:** B2's first physical 3D target. **Type:** qualification.

**Evidence:** `docs/validation/fx-savage3d2.md:56` records the earlier physical minimum-gate failure and its repaired register sequence. Current `src/kernel/drivers/video/s3savage/savage3d_owner.c:860` clears qualification on failed gates; `:885` reports full-size/perspective/D24/RGB565 separately. `src/kernel/drivers/video/s3savage/savage3d.c:952` requires real qualification for admission. A host fake or first untextured triangle does not prove playable hardware rendering.

**Implement:** complete the minimum, full-mode, texture/perspective and required attachment-format trials on the exact T23 revision; fix only observed gate failures and measure real game frame/audio/CPU budgets. Retain software fallback for unqualified states. This item does not repeat the in-flight acceleration-loss fix.

**Primary sources:** S3 RE046-B register manual and exact SuperSavage vendor sequence cited in the validation record; [Linux Savage command implementation](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/savage/savage_state.c?h=v6.1), pinned Mesa/X.Org sources.

**Host proof:** replay observed failing packets/state, independent pixel/depth/texture oracle and guard/restore tests. **Size:** M–L. **Runtime:** physical SuperSavage essential; QEMU cannot prove this silicon path.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-savage-qual-report.md`.
