# fx-beta-imm: IMM calls no longer terminate programs

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-imm`, branch `wt/fx-beta-imm` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 2, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 2: Remove fatal IMM startup calls

**Blocks:** B2 clients importing the ordinary input-method initialization APIs, even on an English desktop. **Type:** implementation.

**Evidence:** `docs/design/research/win32-layer-2026-10-14.md:235` records actual period imports. `scripts/win32/stub_signatures.py:39` classifies `ImmAssociateContext` as fatal; generated `build/apps/win32/generated/imm32.c:6` traps. Other required IMM exports remain failure stubs. The reused imm32 candidate is `qualified=false` at `config/wine-upper.json:26782`; no authoritative authored replacement is installed by `scripts/win32/builtins.py`.

**Implement:** the bounded context/association behavior needed by imported A/W IMM APIs, including a correct no-active-IME path, or qualify the existing Wine candidate. Disabling an IME must not terminate the application. Full multilingual composition is a separate scope decision.

**Primary sources:** [Microsoft ImmAssociateContext](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immassociatecontext), pinned Wine 10.0 IMM interfaces.

**Host proof:** real-PE import and calls, null association/save/restore, invalid HWND/HIMC, window destruction and thread exit; no W21/fatal diagnostic. **Size:** M. **Runtime:** QEMU original-client startup; hardware input confirmation.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-imm-report.md`.
