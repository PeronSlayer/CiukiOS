# fx-os-devices: make the existing device preferences actionable

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-devices`, branch `wt/fx-os-devices` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 6, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 6: make the existing device preferences actionable

**Inventory rows:** MM-3, MM-4, CP-12, IN-8; AX-9 only for its mixer/device-selection portion. **Verified state:** substantive partial.

**Evidence:** `apps/control/app.c:2394` and `:2395` display preferred playback/recording as fixed labels, not selectors. `tests/host/desktop/sounds_control_test.c:120` expects the fixed recording label. `docs/design/g22-multimedia.md:220` explicitly says alternate playback/recording/MIDI selection is unimplemented; `:231` records analog boost/gain gaps. Separately, `src/kernel/drivers/i8042_touchpad.inc:341` hard-codes edge/two-finger scrolling, `:345` fixes gesture thresholds, and `:367` synthesizes tapping. `src/kernel/include/ciuki/touchpad.h:23` exports a read-only snapshot. `tests/host/i8042_touchpad_test.inc:71` tests protocol/gesture operation, not preferences. Later `f1-122-report.md:27` confirms that read-only interface; `fx-w32audio-report.md` concerns audio operation and does not provide preferred-device UI/routing.

**Implement:** enumerate genuinely usable playback/capture/MIDI endpoints, persist the user's preferred endpoint and route new default-device opens consistently for native and WinMM clients. Expose recording gain/boost only for backends that implement it; do not create dummy choices on single-device machines. In Mouse properties add supported touchpad tapping and scrolling enable/disable choices, with live application and persistence. These are grouped because both extend the same Control Panel/controller/settings files; implement in reviewable subparts within one ownership slot.

**Windows behavior/source:** Resource Kit Table 23.1 (`wrkc23_2.htm:89`, `:93`) describes Mouse and Multimedia options; Ch. 12 (`wrkc12_2.htm`) describes recording/device configuration. Touchpad switches are vendor-driver-style options, not a claim that stock Windows 98 defined identical thresholds. Preserve supported driver semantics and measure existing resource use before broadening admission.

**Host tests:** two fake audio endpoints with distinct identities, unavailable-default fallback, reopen routing, busy streams, independent source gains and per-user persistence; native/WinMM default agreement. Replay Synaptics/ALPS packets with tap/scroll individually off/on, physical buttons unaffected, reconnect and malformed settings. Extend sounds-control, kernel audio and i8042 fixtures.

**Size:** L. **Files/ownership:** `apps/control/app.c`, `app.h`, `main.c`, config/job adapters, audio endpoint/default selection and `sdk/win32/audio` default resolution, `src/kernel/drivers/i8042_touchpad.inc`, touchpad settings interface, sounds-control and i8042 tests. Serialize with control-panel changes in already queued directives; this does not reopen fx-gamecal or any fx-beta audio/input directive.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-devices-report.md`.
