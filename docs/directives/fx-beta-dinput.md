# fx-beta-dinput: DirectInput COM activation and controller identity

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-dinput`, branch `wt/fx-beta-dinput` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 29, 30, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 29: Implement DirectInput class factories

**Blocks:** B2 clients creating DirectInput via COM. **Type:** implementation.

**Evidence:** `sdk/win32/input/directinput.c:1273` unconditionally returns DIERR_UNSUPPORTED from DllGetClassObject, while `:1284` reports registration success. Factory APIs themselves are implemented, and `scripts/win32/input.py:57` explicitly labels this export a W21 stub. COM activation is therefore a separate missing path.

**Implement:** correct IClassFactory, class/IID registration, uninitialized CreateInstance/Initialize lifecycle, aggregation errors, LockServer and unload accounting for supported DirectInput versions. Route devices to existing input code.

**Primary sources:** [Microsoft IClassFactory](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nn-unknwn-iclassfactory), [DirectInput device creation](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417803(v=vs.85)), pinned Wine DirectInput implementation.

**Host proof:** real-PE CoCreateInstance for supported CLSIDs/IIDs, invalid/aggregation/uninitialized/error cases and unload after final release. **Size:** M. **Runtime:** QEMU original-client activation; hardware controller/input validation.

## Audit item 30: Preserve saved DirectInput controller identity

**Blocks:** B2 clients saving a controller selection across boots/reconnects. **Type:** implementation.

**Evidence:** `sdk/win32/input/directinput.c:94` constructs the instance GUID from device slot, generation and session. `docs/design/directx.md:100` explicitly states this is a boot locator, not persistent hardware identity. `build/codex/fx-dsound3d-report.md:124` retains the transport-extension requirement; current code still matches it.

**Implement:** expose the existing calibrated Game Controllers hardware identity through a reviewed read-only transport and derive a persistent instance GUID, while retaining generation/session validation for open handles and honest distinction of indistinguishable devices. No force-feedback scope expansion.

**Primary sources:** Microsoft DirectInput DIDEVICEINSTANCE/instance GUID rules, period device enumeration SDK, upstream Wine joystick identity handling.

**Host proof:** selection survives reorder/reboot/reconnect, stale handles cannot read replacements, two identical controllers have documented disambiguation and calibration remains matched. **Size:** M. **Runtime:** QEMU transport plumbing; physical USB/game-port devices and restart required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-dinput-report.md`.
