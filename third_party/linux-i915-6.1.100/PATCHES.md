# Changes to the upstream Linux v6.1.100 files

None. Every file in this directory is byte-identical to the file of the same
path in `linux-6.1.100.tar.xz` (SHA256SUMS; tests/host/test_i915_port.py
checks every hash on each run).

The port adapts Linux to CiukiOS only outside these files:

- `src/kernel/drivers/video/intel2d/i915/include/`: the Linux service headers
  (`ciuki_i915_linux.h` and one-line `linux/`, `asm/`, `trace/`, `xen/`
  headers). They replace kernel headers that are not vendored, never an i915
  or DRM header of this tree.
- `src/kernel/drivers/video/intel2d/i915/port.c`: the Linux services.
- `src/kernel/drivers/video/intel2d/i915/{probe,drm,region,verifier}.c` (round 2): the
  platform glue - the probe/teardown order on the display owner's lease, the DRM core
  the module calls until the shared linuxdrm layer lands, the window-backed memory
  region, the CiukiOS batch verifier - each naming the upstream function and lines it
  follows. Round 1's `seam.c` stand-ins are gone: those units are compiled now.
- `src/kernel/drivers/video/intel2d/i915/excluded.c`: the functions of units not
  compiled, classified ABSENT (the upstream gen2/gen3 no-op), REFUSED (uAPI features
  CiukiOS does not offer) or EXCLUDED (paths gen2/gen3 never take: a port fault).
  The shrink/purge list bookkeeping of `gem/i915_gem_shrinker.c` 475-588 is reproduced
  there (no shrinker is registered; round 2 review).
- `src/kernel/drivers/video/intel2d/i915_drm.c` (round 2, outside the port object): the
  intel2d owner's CiukiOS DRM driver (id 15) that calls the port's `i915_port_*` seam.

When a later round must change an upstream file, the hunk is listed here with
its reason, and UPSTREAM.json `changes` names the file.
