# Self-test acceptance fixtures

`t23.log` and `t23.serial` are recorded output of the production model and
check table through `SelftestTests.setUpClass` in `tests/host/test_selftest.py`
(`T23.LOG` and `t23-serial.txt`). They describe the host harness's fake T23,
not a QEMU run or physical evidence. The harness does not run the controller's
file writer: the final `LOG writes=1 error=0` and matching post-END
`selftest.log` record are authored controller-format envelopes for these tests.

Acceptance tests mutate paired check lines, figures and totals to exercise
allowed absence, unexpected SKIP, exact known-failure and FAIL mappings;
the original PASS figures and continuation/detail records remain recorded
production output. None of these fixtures qualifies a QEMU deviation.
