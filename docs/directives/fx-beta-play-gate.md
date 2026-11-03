# fx-beta-play-gate: Sustained Win32 play and dynamic import coverage

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-play-gate`, branch `wt/fx-beta-play-gate` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 20, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 20: Require sustained Win32 play and dynamic import coverage

**Blocks:** B2/B5 compatibility beyond a first frame. **Type:** acceptance.

**Evidence:** `tests/suites/acc-t23.json:681` waits for first presentation and then quits. `docs/design/win32-personality-contract.md:1288` requires at least three minutes with non-silent sound and no unhandled stub, plus resource/FPS evidence at `:1294`. The research census is finite; exports alone miss dynamically loaded helpers and optional branches. Codecs explicitly generate clean unsupported exports (`scripts/win32/codecs.py:131`), including direct VfW helpers; clean failure is not proof a required play path works.

**Implement:** private generic workload records covering 2D/3D play, network, audio, input, intro/media and natural exit; collect static imports plus runtime LoadLibrary/GetProcAddress/stub demand. Compare demand with implementation coverage, including msacm/msvfw/mciavi, and fail only required unsupported calls. Do not duplicate the excluded game-exit fix.

**Primary sources:** period Microsoft DirectX/VfW/ACM SDKs; [Microsoft DirectSound](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416960(v=vs.85)); pinned Wine export specs.

**Host proof:** real-PE import census with ordinal/dynamic lookup, codec decode fixtures, call traces and negative stub detection. **Size:** L. **Runtime:** QEMU functional play and physical FPS/audio/CPU/memory measurements required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-play-gate-report.md`.
