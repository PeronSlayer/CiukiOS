# Self-test acceptance fixtures

`t23.txt` and `t23.serial` are recorded output of the production model and
check table through `SelftestTests.setUpClass` in `tests/host/test_selftest.py`
(`T23.LOG` and `t23-serial.txt`). They describe the host harness's fake T23,
not a QEMU run or physical evidence. The harness does not run the controller's
file writer: the final `LOG writes=1 error=0` and matching post-END
`selftest.log` record are authored controller-format envelopes for these tests.
The disk report uses `.txt` so the repository's `*.log` ignore rule does not
omit this required fixture from fresh worktrees.

Acceptance tests mutate paired check lines, figures and totals to exercise
allowed absence, unexpected SKIP, exact known-failure and FAIL mappings;
the original PASS figures and continuation/detail records remain recorded
production output. None of these fixtures qualifies a QEMU deviation.

Regenerated for the 42-check table of fx-gap61 round 4 (41 PASS, 1 SKIP:
`dos.mode` and `network.adapters` added since the 40-check table of
fx-selftest2) by
running `SelftestTests.setUpClass` and keeping `T23.LOG` and
`t23-serial.txt`; the authored controller envelope is the final
`LOG writes=1 error=0` line and the post-END `selftest.log` record whose
`bytes=` is the size of `t23.txt`. These are synthetic fixtures: no real or
QEMU run produced them.
