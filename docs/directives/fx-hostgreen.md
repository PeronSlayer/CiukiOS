# fx-hostgreen — host suites green on the integrated tree before the 1 GiB image

Integration head wt/beta-img53L (f752927c6). These host tests fail already on the integration head (not caused
by the latest lanes) and block the image, because every merge needs green host suites:

1. `tests/host/l10n/test_l10n.py` — locale-folder check fails.
2. `tests/host/.../test_diskmgmt.c` line ~754 — assertion fails.
3. `tests/host/test_boot_modes.py` splash test — link error around `console.c`.

For each: find which commit broke it (git log/bisect on the files involved), decide whether the product code or
the test is wrong (the product behaviour wins only if it matches the owner's documented decisions and Windows
98 behaviour), fix it properly, and prove it with the suite. Do not weaken assertions to make them pass.
Then run the complete host suite set the way the lead does before an image (see docs/design/test-architecture.md
and tests/host runner entry points) and list any other failure with its cause.
Do NOT touch src/kernel/drivers/video/s3savage/* or src/kernel/core/display.c (another lane owns them);
tests/host/test_savage_ddx.py is also owned by that lane. No QEMU, no image builds, no commits.
Report: build/codex/fx-hostgreen-report.md.
