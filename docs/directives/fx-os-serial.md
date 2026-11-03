# fx-os-serial: save reusable direct-serial transfer connections

- **Written:** 2026-11-04 01:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-serial`, branch `wt/fx-os-serial` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 15, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 15: save reusable direct-serial transfer connections

**Inventory rows:** AX-8. **Verified state:** substantive partial; X/Y/ZMODEM and basic Kermit already exist.

**Evidence:** `apps/serial/serial.h:8` explicitly leaves saved connections separate. `apps/serial/serial_main.c:62` rejects a supplied file path; `serial_model.c:39` starts with fresh COM1/9600 defaults. `serial_view.c:94` notes that BEL has no sound API connection. `docs/design/accessories-completion.md:44` describes direct COM operation and `:118` the later transfer engines. `tests/host/desktop/serial_test.c:187`, `:256`, `:310` cover model, cable and window behavior. No later inspected report closes saved profiles; the existing inventory correctly preserves this limitation. Priority is low but useful when the user's first transfer of game/configuration files uses a null-modem cable.

**Implement:** File New/Open/Save/Save As for validated direct-COM connection profiles, remembering framing, port, echo/line-end/ANSI choices and supported flow-control policy. Reopening a profile must configure that connection and report busy/unavailable ports accurately. Complete supported CTS/RTS flow control and route received BEL through the existing configured sound/visual policy. Keep modem dialing, PPP, new UART hardware and automatic/batch transfer protocols outside scope. Do not claim binary .ht compatibility without a format contract.

**Windows behavior/source:** Resource Kit Ch. 21, “Using HyperTerminal” (`wrkc21_2.htm:284`, `:374`) describes reusable connection-specific properties. Microsoft's [DCB](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-dcb) documents flow-control semantics. Use the existing native UART interfaces rather than adding a Windows modem stack.

**Host tests:** profile round trip/reopen with nondefault port/settings, malformed/truncated input, missing file, failed save and busy port; CTS transitions during queued transfers must preserve bytes and resume correctly. Verify cancellation, BEL policy and independent profiles. Extend serial model/UART-pump/window tests, retaining existing wire-corruption/ACK coverage.

**Size:** M. **Files/ownership:** `apps/serial/serial_main.c`, `serial_view.c`, `serial_model.c`, `serial.h`, a profile persistence module, existing UART flow-control adapter only if needed, `tests/host/desktop/serial_test.c`. No changes to printing/modem hardware scope.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-serial-report.md`.
