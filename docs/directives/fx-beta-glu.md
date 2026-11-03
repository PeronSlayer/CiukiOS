# fx-beta-glu: GLU32 runtime

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-glu`, branch `wt/fx-beta-glu` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 32, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 32: Provide the GLU32 runtime

**Blocks:** B2 OpenGL clients importing GLU utilities. **Type:** implementation/deployment.

**Evidence:** `tests/host/win32/wine_specs/dlls/glu32/glu32.spec:6`, `:23`, `:34` describe mipmap/view/projection exports, but `scripts/win32/builtins.py:104` only appends opengl32, with no glu32 builder, qualified reused record or builtin store entry. Source discovery found ABI reference material, not a GLU runtime. All GL 1.1 opengl32 wrappers being exported does not supply this separate DLL.

**Implement:** a licensed bounded GLU implementation (or qualified upstream port) for census-required projection/mipmap/quadric/tessellation calls, using the existing GL context and scalar baseline; record remaining optional utilities honestly.

**Primary sources:** [Microsoft GLU functions](https://learn.microsoft.com/en-us/windows/win32/opengl/glu-functions), [OpenGL/GLU upstream references](https://www.opengl.org/archives/resources/faq/technical/gettingstarted.htm), pinned Wine export spec.

**Host proof:** PE import closure/GetProcAddress, matrix/numerical oracles, mip levels/pixel alignment, callbacks and malformed tessellation inputs, no mandatory SIMD. **Size:** M–L. **Runtime:** QEMU original-client start/render; physical software/hardware GL comparison.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-glu-report.md`.
