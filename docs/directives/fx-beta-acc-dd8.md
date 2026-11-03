# fx-beta-acc-dd8: Indexed DirectDraw and palette restoration in acceptance

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-acc-dd8`, branch `wt/fx-beta-acc-dd8` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 19, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 19: Gate indexed DirectDraw and palette restoration

**Blocks:** B2 8-bit Win32 games, B5. **Type:** acceptance.

**Evidence:** `scripts/win32/ddraw.py:20` builds the authored implementation; existing host tests are substantial. The acceptance table has no dedicated Win32 indexed DirectDraw case, and the DOS fullscreen tests are a different API. `docs/design/win32-personality-contract.md:1292` specifically requires repeated focus transitions with at least two indexed workloads.

**Implement:** production Win32 320x200/640x480 indexed surfaces, palette cycling, flip/blit/color key, ten focus round trips, loss/Restore/re-upload and restored desktop palette/input. Verify actual pixels and outcomes, not only mode/event records. This does not duplicate the in-flight lost-acceleration repair.

**Primary sources:** [Microsoft surface Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore), period DirectDraw palette/cooperative-level SDK definitions.

**Host proof:** generation-specific COM/palette/surface fixtures and PE replay with loss/focus ordering, pixel goldens and allocation baselines. **Size:** M. **Runtime:** QEMU then real Savage scanout/mode transitions.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-acc-dd8-report.md`.
