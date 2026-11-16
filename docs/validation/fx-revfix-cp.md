# Control Panel review corrections

Research checked on 2026-11-15, before implementation:

- Microsoft [PSN_APPLY](https://learn.microsoft.com/en-us/windows/win32/controls/psn-apply)
  permits closing only after the changes have been applied successfully.
- Microsoft [PSN_RESET](https://learn.microsoft.com/en-us/windows/win32/controls/psn-reset)
  defines Cancel relative to the last successful Apply.
- Microsoft [WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange)
  requires consumers to reload settings after a change.
- Microsoft [GLOBAL_USER_POWER_POLICY](https://learn.microsoft.com/en-us/windows/win32/api/powrprof/ns-powrprof-global_user_power_policy)
  describes XP user policy; CiukiOS instead retains the explicit machine
  button/lid scope in `user-security-contract.md` section 7.1 (sec-k08).
- Linux man-pages [mkstemp](https://man7.org/linux/man-pages/man3/mkstemp.3.html):
  temporary creation uses exclusive creation rather than truncating another
  writer's file. CiukiOS already implements this in `sdk/libciuki/posix.c`.
- Owner-provided Windows 98 Resource Kit, read-only `build/rskt/wrkc07_2.htm`,
  `wrkc07_3.htm` and `wrkc23_2.htm`: personal profiles and system policy are
  separate, and Table 23.1 identifies the applets. No media content is copied.

Repository comparison and decisions: admission of a mixer request was reported
as success before the worker wrote the hardware and preference store. Reply
only after that worker completes, and propagate persistence failures. First
profile submission is not evidence that a file exists. Power and Display must
merge individual changed members against the latest saved state. A property
save must exclude other property saves across the read, merge and durable write;
contention leaves the draft retryable. Reload submission follows persistence,
and a failed submission keeps Apply enabled and OK open. Use the shared
OK, Cancel, Apply row and keyboard default for every staged property sheet.

Host commands, regression evidence and remaining runtime qualification are in
`build/codex/fx-revfix-cp-report.md`.

Host result: each of the eight findings has an assertion failure against its
old implementation. The desktop audio model, settings persistence, themes,
settings I/O and 1,928-frame UI audit pass; the five touched C units compile for
i686. The 124 changed UI frames differ only inside the command row. Leak-enabled
applet/jobs/completion tests finish their functional assertions but cannot
complete LeakSanitizer shutdown in the implementer's ptrace-restricted sandbox.

The private guard also covers Date/Time, Regional, wallpaper and older personal
file operations. Date/Time and Regional retain reload-only retry state after a
successful write and failed notification submission. Normal completion, failure
and teardown release the guard. An abruptly killed saver may leave a lock file;
it fails closed until an authorized recovery removes it. Automatic orphan
recovery and coordination with background desktop/removal-owned writes remain
lead integration decisions; no PID-only lock stealing or new kernel API is used.

Merge continuation (date checked with `date`, 2026-11-16): rechecked the Microsoft
references above and the same read-only Resource Kit sections before resolving
the conflicts with fx-polish1/fx-cpfunc2. Keep the shared default-OK command row,
the incoming Power/Regional choice lists and settings broadcasts, and both sets
of host regressions. Regional Apply must merge the incoming per-field edits
inside the existing read/merge/save guard. If the combined symbols are invalid,
release that guard before returning the validation error. This preserves the
retry contract while retaining independently saved Regional fields. The added
`regional_merge_guard` regression verifies validation failure, guard release,
retry, merged baseline and reopen persistence.

The combined UI record renders 1,928 frames with zero model findings. All 124
hashes changed relative to the incoming branch were reviewed in command-row
crops across both schemes and languages; full Date/Time, Sounds, Power,
Regional and game-port frames were inspected as well. The control localization
lane passes all six tests; the catalog check passes for 8,806 marked strings.
Preferences and production jobs reach their final PASS markers, including both
branches' regressions, then exit unsuccessfully at the existing LeakSanitizer
ptrace restriction. Leak detection remains unchanged. Exact continuation
commands and the final pin-comparison result are in the implementation report.
