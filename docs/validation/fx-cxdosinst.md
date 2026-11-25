# DOS installer replay screen observation

Directive: `docs/directives/fx-cxdosinst.md`. Investigation: 2026-11-25.
Host evidence only; no QEMU or image build in this lane.

## Sources and implementation decision

The [QEMU QAPI screen capture definition](https://github.com/qemu/qemu/blob/master/qapi/ui.json)
captures the display contents, with PPM the default and PNG an explicit format.
It does not remove desktop chrome or DOS text rows. The local Microsoft
Windows 98 Resource Kit, chapter 25, `wrkc25_3.htm`, “Running Games”, describes
both windowed and full-screen DOS programs, with ALT+ENTER switching between
them. Keep that distinction in the observer: the desktop work-area crop is
appropriate for a window, while a DOS full screen needs its entire picture.
Use the existing VM/generation-bound `[dosvm] fullscreen=0|1` records; do not
change the guest display, add a text logging protocol, or weaken `changed`.

The [QEMU icount documentation](https://www.qemu.org/docs/master/system/invocation.html#icount)
also establishes that virtual and host time can differ. Reviewed
`34091423e` (fx-cxaccrun) and `d52fe9013` (fx-accsleep): those change the
acceptance bootstrap and outer case clock, whereas `dos_calibrate.Session`
runs its own action/settle loop after the bootstrap. Its calibrated pauses,
quiet sampling and fixed settles still use host time. The cropped-prompt
failures are not expired acceptance step budgets. Keep those calibration
timings in this fix; Quake needs fresh lead calibration of actual readiness,
not an assumed larger delay or a clock conversion that cannot establish it.

## Saved evidence

Read-only runs under
`/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-t23/`,
image SHA-256 `e1452a33f7c6458d8af79773a28190c0ca71a53879640b553ec810723f91e96e`:

| Case | Run | Unmatched steps explained by cropped prompt rows |
| --- | --- | --- |
| duke3d | ed0082e1 | sound-setup-1 |
| keen4 | f1725a26 | sound-setup-1, installed-return-1 |
| heretic | d2c55e3a | installed-return-1 |
| rott | d2b0a3c8 | sound-setup-1 |
| wolf3d | c42c8aa5 | sound-setup-1, installed-return-1 |

These are seven waits, all typing `C:` and Enter. Each has `changed=true`,
two or more fresh idle perf records, and a prompt visibly changed only in
the top or bottom 32 pixels of a 640x400 DOS full screen. The observer calls
`acceptance.Session._pace_hash` with its default desktop crop, y=32..367.
Consequently the real command output never counts as a changed screen.
The PNGs show successful input, not an installer-screen change requiring
new keys. The preceding/failing screen pairs are measured in the lane report.

`text_source=unavailable` is expected here: every expectation in these six
cases is null. No `--calibrate-text` is requested. The optional
`[dos-calibrate]` parser has no production emitter; the DOS Box clipboard's
TEXT_CHUNK call is a separate path. The promoted files record PNG evidence,
not text matches. Full-screen mode retention (`53d798523`, fx-dosfsmode)
keeps an owner across its mode changes, so a prompt can stay full screen.
The runner's longstanding desktop crop is inappropriate for that picture.
The later VGA snapshot work (`46c561542`, fx-gamesquit) changes the kernel's
capture path; this runner instead uses QMP `screendump` of the physical
display. Neither that work nor sparse text repaint (`0c440d138`,
fx-doswinlag) removed a text record emitter: none exists. The unavailable
historical calibration frames prevent attributing the first occurrence of
the crop defect to one particular guest commit.

## Quake requires lead recalibration

Run `2e2a1080` first advances too early at `original-installer-7`:
`09-original-installer-7.png` still shows LHA extracting ID1/PAK0.PAK,
although the idle/quiet heuristic passed. Its final perf rows include
INT 16h polls during extraction. `sound-setup-1` through `sound-setup-8`
then send the launch/quit sequence while extraction is still running
(`17-sound-setup-8.png`). Later return commands reach the running game:
`20-installed-return-3.png` shows gameplay and
`21-installed-return-4.png` shows the Single Player menu, with no clean
EXIT/cleanup. All five unmatched steps (sound-setup-8 and
installed-return-1..4) are real replay failures, not missing text evidence.

Re-explore Quake from `original-installer-7`, verify the extraction-complete
prompt before the Enter in `sound-setup-1`, then verify sound-setup-1..8
and installed-return-1..4. Promote a new complete reviewed run. Existing
idle/poll counters cannot prove that this self-extractor is ready for input;
do not replace a failed gate with success or alter the reviewed calibration
without a measured run. No changed installer binary or kernel fault has
been established by these artifacts.

## Host verification

Sequential checks with `nice -n 19` and the authorized sandbox-only
`ASAN_OPTIONS=detect_leaks=0`: calibration 71/71 passed; blink/quiet 14/14
passed; acceptance 174 passed with one existing skip and two socket-creation
EPERM errors. With only those two sandbox restrictions skipped in memory,
acceptance passes (177 tests, three skips); no repository skip was added.
All seven saved PNG pairs reproduce `unmatched` with the old crop and
`idle` with the full picture. The new tests fail in the five intended
assertions against the original observer. Exact commands, source links,
limitations and outside-sandbox reruns are in
`build/codex/cxdosinst-report.md` (also copied to the directive's
`build/codex/fx-cxdosinst-report.md`). No live acceptance claim is made.
