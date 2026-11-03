# fx-beta-dsound-com: DirectSound COM activation

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-dsound-com`, branch `wt/fx-beta-dsound-com` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 31, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 31: Supply DirectSound COM activation

**Blocks:** B2 clients instantiating DirectSound through COM. **Type:** implementation/export coverage.

**Evidence:** `sdk/win32/audio/dsound.c:1018` through `:1086` define creation/enumeration/capture exports; generated `build/apps/win32/dsound.dll.def:1` has only those eight. No DllGetClassObject/DllCanUnloadNow class-factory route exists in the production dsound sources. This is not a missing playback, 3D or capture engine.

**Implement:** supported DirectSound/DirectSound8 and capture class factories, initialization state, CLSID registration and unload accounting over the existing mixer. Separately census GetDeviceID/full-duplex imports; do not assume all DX8 optional features are needed for beta.

**Primary sources:** [Microsoft DirectSound reference](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416960(v=vs.85)), [IClassFactory](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nn-unknwn-iclassfactory), pinned Wine dsound classes.

**Host proof:** real-PE CoCreateInstance/Initialize/play/capture/release, correct IID/version/aggregation errors and worker/native stream cleanup. **Size:** M. **Runtime:** QEMU original-client route and hardware sound required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-dsound-com-report.md`.
