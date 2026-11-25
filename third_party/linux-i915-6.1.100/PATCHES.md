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
- `src/kernel/drivers/video/intel2d/i915/seam.c`: round-1 stand-ins for upstream units
  not ported yet, each naming the function and lines it follows.
- `src/kernel/drivers/video/intel2d/i915/excluded.c`: refusal stubs for paths gen2/gen3
  never take or CiukiOS does not admit (reset, heartbeat, gen5+).

When a later round must change an upstream file, the hunk is listed here with
its reason, and UPSTREAM.json `changes` names the file.
