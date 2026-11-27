# fx-area-selftest — automated runtime proof of every inventory area on the trial machine (owner 2026-11-19)

Part of docs/directives/fx-areas.md. Existing pieces: docs/directives/fx-selftest.md, fx-selftest2.md,
fx-acc-selftest.md (the T23 self-test boot and its report), the SSH service (ciuki-run, ciuki-screenshot, ciuki-logs),
the acceptance runner (tests/suites/acc-t23.json) for QEMU.

Required: a self-test the lead starts over SSH on the trial machine (no reboot needed for most areas; a self-test
boot where a reboot is required) that drives every area of fx-areas.md the way a user does, with no human: launches
each program and Control Panel applet and checks it opens, loads its data within a bound and closes; Start menu
and icons (each entry's icon distinct); window drag/scroll timing records; a GL and a DirectDraw test program with a
mode change and the input route armed; a DOS program with video and Sound Blaster timing; an installer fixture
install/uninstall through Add/Remove; stand-by/resume with USB and audio checks; volume/brightness keys simulated
where possible. It writes one report with PASS/FAIL per inventory row and the evidence records, fetched by the lead
over SSH (scp). No commercial game bytes in tracked files: use the authored fixtures and the bundled programs.
Host tests for the driver logic; the lead runs it on the T23. Report build/codex/fx-area-selftest-report.md.
