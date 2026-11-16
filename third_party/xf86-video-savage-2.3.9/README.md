# X.Org Savage 2.3.9 for CiukiOS

`upstream/` is the **entire, unmodified** release tree, including unused X
server integration and video/DRI sources. `SHA256SUMS` covers every file.
The authoritative release archive is
[xf86-video-savage-2.3.9.tar.bz2](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
SHA-256 `2c93c4db1f71e725dda0caee5821253129d4b52d7aa0fd720593e7769bceec86`.
See `upstream/COPYING` and the individual source notices, including the LRMI
notice in `savage_vbe.h`. No upstream source file has been patched in place.

`ciuki/generate.py` verifies the inventory and produces a deterministic C
compilation view of the routines currently reached by the private port. Run
it with `--check` to verify the view is current. All adaptations are in
[PATCHES.md](PATCHES.md). The platform boundary and entry-point adapter are
`src/kernel/drivers/video/s3savage/ddx.[ch]`; X server types remain private.

The port is wired into the production registry, display mode provider,
accel_ops and Mesa/DRM lifecycle. The independent Savage register drivers have
been deleted. X server services come from `src/kernel/drivers/video/xddx/`.
See `docs/design/savage-ddx-port.md` and the verification report at
`build/codex/fx-savageddx-report.md`. Host evidence does not qualify hardware.

Host gate: `nice -n 19 bash scripts/test/host_kernel_tests.sh --savage-ddx`.
`--ubsan` selects a UBSan-only companion run; the default ASan/UBSan run keeps
LeakSanitizer enabled and must pass separately on a host that permits it.
