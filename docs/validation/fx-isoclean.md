# Public ISO program visibility

The owner directive `docs/directives/fx-isoclean.md` requires test helpers to
stay outside the user's application lists. The directive names no external
specifications. Research checked Microsoft's [Application Registration](https://learn.microsoft.com/en-us/windows/win32/shell/app-registration)
(search paths and application registration are separate from shortcuts) and the
owner-supplied Windows 98 Resource Kit `wrkc07_3.htm`, profile contents,
particularly the Start Menu folder description. Modern Windows registration
flags are not used as Windows 98 evidence or implemented here.

Repository inspection found that the image map feeds CD Setup copy lists, SFC
and the native layout bundled inventory. The shell scans `/Programs` for launch
records; its menu groups seed shortcuts. Add/Remove Programs scans application
and shortcut roots, not `/System/tests`.

Decision (Round 2 supersedes the original gfxdemo removal): remove unused
`hello` from installed payload maps; retain `gfxdemo` for the installed area
self-test checks `gfx.gl_fullscreen` and `gfx.gl_window`, and retain `demo`
(f2-desktop crash-isolation), `libc_smoke` (f2-runtime libc-smoke) and `sectest` (sec-users and acc-t23) in `/System/tests`. Keep their bare launch
names in the shell's internal inventory, with hidden categories and no shortcut
group. Explicit system paths remain usable by the kernel probes. Area Self-Test,
Hardware Report, Log Viewer and Direct Cable Connection are user diagnostics or
applications and retain their existing placement. Source demos and SDK build
validation remain available to developers without being installed applications.

Host verification and the complete audit are recorded in
`build/codex/isoclean-report.md`; guest execution belongs to lead validation.

The required native layout gate also exposed inherited classification drift.
Reviewed release/VM lexical references, existing sealed resize aliases and
ISO-runner/profile evidence paths were recorded explicitly in
`config/native-layout-classes.json`; their implementation and migration behavior
were not changed. Final host verification passed the staging/CD, menu/icon,
security runner, terminal, visibility and native layout checks. The report names
the sandbox leak-check limit and the optional broad Properties pin mismatch.

Round 2 corrects the five Run-dialog input batches to the runner's allowed
100 ms maximum, validates every case of both edited suites before guest use,
and checks the installed area self-test manifest. Host launcher contracts
distinguish removed `hello`, the hidden `libc_smoke` probe and visible console
applications. The hidden `gfxdemo` keeps its graphical channel, original bare
name and benchmark arguments; image/app maps, SFC/update baselines and the CD
fixture cover its system location. The generated Hardware Report log schema
was refreshed from the sources. No public ABI or SDK header changed.
