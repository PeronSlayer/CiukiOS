# Changes to the upstream files of linux-nouveau-6.1.100

None. Every file is byte-identical to the upstream archive; `SHA256SUMS` records the upstream bytes and `tests/host/test_nv30_port.py` verifies them.

Platform glue lives in src/kernel/drivers/video/nv2d/nouveau61 (port.c, excluded.c, device.c, include/); it is not a change to these files.
