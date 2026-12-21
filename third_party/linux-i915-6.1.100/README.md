# Linux v6.1.100 i915 (gen2/gen3) and intel-gtt

Vendored for the CiukiOS Intel gen2/gen3 3D lane (directive fx-i915; contract
`docs/design/f7-family-intel-gen2-gen3.md`). Only the files the port compiles
and the headers they include (the exact `clang -M` closure) are kept, unmodified; `UPSTREAM.json` records the
archive, its SHA-256 and every file hash, `PATCHES.md` the changes (six
patches, applied to copies by the recipe; fx-intelops Round 3 adds the
complete shmem/GEM filesystem units and retires the private system region;
the fx-intelops final round adds the ACPI units `display/intel_opregion.c`
and `display/intel_acpi.c`, unmodified; fx-intelops round 2 of 2026-12-19
adds the ioctl units `i915_ioctl.c`, `i915_query.c`, `i915_perf.c` and
`gt/intel_sseu.c` with `i915_ioctl.h` and `i915_query.h`, unmodified).
The build recipe is `src/kernel/drivers/video/intel2d/i915/build.py`; the host test is
`tests/host/test_i915_port.py`.
