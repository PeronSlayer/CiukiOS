# Integration host-suite corrections

## Sources and decisions

The scope is `docs/directives/fx-integfix7.md`. K2's
[module contract](../design/kernel-modules.md), especially KM10.3 and
KM10.7.1, owns module entry and lifetime. The
[graphics admission audit](fx-gpugates.md) owns driver rule 1: historical
records are diagnostic; real bring-up, faults, ownership and bounds decide
whether an implemented path can run.

Primary-source research before implementation:

- [Linux 6.1 DRM initialization](https://docs.kernel.org/6.1/gpu/drm-internals.html#driver-initialization)
  publishes a device after initialization, withdraws it before teardown,
  and protects hardware access with entry/exit lifetime guards. The GL host
  fixtures that link `render3d_native.c` need K2's corresponding binding
  callbacks. Their display owners are built-in models, so entry succeeds
  with a zero binding token, as `display_driver.h` specifies. Production
  entry refusal and drain coverage stays in `kmod_native_entry_test.c`.
- [Linux 6.1 DRM ioctl source](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_ioctl.c),
  `drm_ioctl_permit`, the core ioctl table and `drm_setclientcap`, distinguish
  render clients from primary clients. SET_CLIENT_CAP has no
  DRM_RENDER_ALLOW flag: a render client receives EACCES before the handler;
  a primary client on a driver without DRIVER_MODESET receives EOPNOTSUPP.
  Compare against the pinned v6.1.100 `drm_ioctl.c` in
  `third_party/linux-drm-6.1.100`, whose hashes the suite verifies. The
  adapter opens a render node for the ciukitest DRIVER_RENDER driver.
  Its end-to-end fixture must check the render-client identity and exact
  permission errors; the layer suite must retain the primary-client checks.
- [Linux 6.1 Radeon GEM source](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/radeon/radeon_gem.c),
  `radeon_gem_userptr_ioctl`, checks alignment and flags before allocating,
  requires ANONONLY and REGISTER for writable mappings, and unregisters on
  object release. The pinned v6.1.100 copy in
  `third_party/linux-radeon-6.1.100` is the implementation oracle. CiukiOS's
  existing `0001-userptr-pin-error.patch` additionally rejects null,
  above-4-GiB and wrapping process ranges before narrowing, and propagates
  pin failures. Keep these exact negative checks and balanced notifier/pin
  accounting; a valid low address must not alias a high invalid address.
- [Linux 6.1 ioctl return-value documentation](https://docs.kernel.org/6.1/gpu/drm-uapi.html#recommended-ioctl-return-values)
  distinguishes unsupported features and permission errors. Do not make
  the layer translate EACCES into EOPNOTSUPP to satisfy a stale fixture.
- Windows 98 Resource Kit, local read-only `wrkc24_3.htm`, Graphics Support
  and Changing Hardware Acceleration Settings: the DIB engine handles
  unaccelerated operations and acceleration settings are user controls.
  Together with driver rule 1 this requires the Radeon AGP marker callback
  to accept historical records without asserting a persisted fallback;
  explicit AGP off and functional bring-up failures keep their coverage.

The web tool could not retrieve the v6.1.100 stable-tree URLs. The accessible
upstream v6.1 source and official 6.1 documentation were checked alongside
the repository's pinned v6.1.100 files; no upstream source is replaced.

The Mach64 lock fixture has two submitter threads sharing one DRM client.
Consecutive CONTROL requests can append to the same bus-master run before
either thread issues PRESENT. Count those appends separately from drained
runs and require exact request accounting, idle before every heap transfer
and present, and no retained run after both threads finish. A lower bound
assuming one drain per CONTROL is not a valid concurrency oracle.

## Evidence

All jobs ran sequentially at nice level 19. The requested sandbox exception
was `ASAN_OPTIONS=detect_leaks=0`; repository sanitizer defaults were unchanged.

- `bash scripts/test/host_kmod_tests.sh --skip-h1` exercised all 72 groups:
  71 passed; the only failure was display nomination trying to create a
  patched i915 file through a worktree cache symlink into a read-only shared
  checkout. Replacing that ignored symlink with a local writable cache let
  the existing recipe regenerate its files. The full
  `test_display_driver_model.py` then passed all 18 tests, including 511
  exclusive PCI pairs and the 176-source build graph. No product source or
  test fixture changed for that cache repair. The original complete-run
  exit 1 is retained in the report; aggregate results are not a full-run
  exit 0 claim.
- The final standalone `test_gpu_admission.py` (5 tests),
  `test_linuxdrm.py --no-personality`, `test_linuxdrm_kernel.py` and
  `test_radeon_kms.py --compile-only` all exited 0. The native DRM checks
  verify both primary EOPNOTSUPP and render EACCES, including the adapter.
- Matrox and UniChrome H1 compile/link and `nm` binding-symbol audits passed.
  H1 execution was excluded. Unchanged native Radeon VRAM, R300 model and
  display3d tiers passed under ASan/UBSan with the explicit leak exception.
- The i386 Radeon CP and Gallium personality binaries compiled and linked,
  but sandbox SIGSYS prevented execution. USERPTR pin/notifier negatives,
  the CP AGP callback and the end-to-end i386 personality still need the
  lead's unrestricted runtime evidence. Existing negative assertions remain
  intact; the generated Radeon source contains the existing range guard.
- The existing optional NVIDIA.CKM dual-link gate skipped because canonical
  module objects were absent under `build/f0`; its static unbind-link checks
  passed. The report lists its focused rerun for the lead's integration output.

Exact commands, results and the outside-sandbox LSan/H1/i386 reruns are
recorded in `build/codex/integfix7-report.md`. Sandbox exclusions do not
establish a full-suite pass. No image, QEMU or hardware evidence is claimed.
