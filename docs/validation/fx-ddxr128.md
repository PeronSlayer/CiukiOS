# fx-ddxr128 host evidence

The Rage 128 native display owner now uses the complete X.Org
xf86-video-r128 6.12.1 DDX on xddx. Contract and primary sources:
[r128-ddx-port.md](../design/r128-ddx-port.md). Every source adaptation is in
`third_party/xf86-video-r128-6.12.1/PATCHES.md`; the pristine archive SHA-256 is
`7d023c2b171f1664e43d12a1d21674079d8065536f82bb95b448bfce4981c741`.

Sequential `nice -n 19` host checks, with the explicitly authorized caller
`ASAN_OPTIONS=detect_leaks=0`, established:

- New DDX model: XAA fill/copy/pattern pixels at depth/bpp 8/8, 15/16, 16/16 and 24/32,
  cursor, DPMS, VT, PLL modes, GPIO base/extension EDID, fake LVDS BIOS and
  retained inactive secondary CRTC, malformed scanout/BIOS and bounded hangs.
  Native callbacks and 640/800 8/16-bpp mode transactions use the real DDX.
- Allocation ledger cleanup and NORMAL arena return; measured peak
  245,000 / 262,144 bytes. Layout changes retire the old server configuration.
- Binary32/conversion/nearest-even arithmetic: 500,000 differential samples.
- 21 i686 DDX objects plus eight kernel glue/CCE objects compile and link;
  only 23 r128_port_* globals escape. No undefined port seam or FPU/SIMD
  instruction remains. The full release inventory and generated views match.
- Shared xddx: six DDX objects link together with 169 unique prefixed globals;
  nm, undefined-symbol and FPU audits pass. The `.c` inclusion of upstream I2C
  and the generated DDC include introduce no conflicting external symbols.
- Registry/marker/lease/provider host fixture, Savage, VESA, Rage128 concurrent
  Mesa ownership, full r128 Mesa/CCE/firmware/verifier and WGL suites pass.
  The CCE platform explicitly asserts DDX reclaim after initialization and
  submission, after restoring the existing shared register set.
- ViRGE, Mach64 and tdfx 64-bit models and all 1,040 / 77 / 45 golden register
  digests pass; their target objects/audits pass. Their 32-bit runtime portions
  terminate with SIGSYS (-31) under sandbox seccomp, so those complete scripts
  are **not** recorded as passes.

The new test is `tests/host/test_r128_ddx.py`; `CIUKI_DDX_I386=1` enables its
optional unrestricted i386 runtime. The script does not change leak-detection
settings. The existing registry fixture uses a DDX seam double for fault
injection; its separate DDX model links upstream and the actual native glue.

LSan and the i386 H1 adapter were excluded as instructed. The worktree's
`build/codex/ddxr128-report.md` and `ddxr128-verification.json` contain exact
commands, results and unrestricted lead reruns. No QEMU, systemd scope,
canonical image build, public ABI/SDK edit, commit, merge or push was performed.
No image SHA or board qualification is asserted. Physical Rage 128/Pro/Mobility
DDC/panel/clock/cursor/DPMS, DOS/firmware restoration and sustained CCE evidence,
plus lead review, unrestricted sanitizers/H1 and integrated acceptance, remain.

## Round 2

The final R128 model also proves that stale-generation cursor upload/move/show
and DPMS callbacks quarantine the native owner without register writes; a
latched DDX fault blocks cursor VRAM uploads and leaves the entire tail intact.
Successful cursor operations preserve an existing lack of CPU idle proof.
Malformed format/pitch/mode requests leave the current transaction untouched.
A refused native firmware attachment preserves CPU access, the picture and the
VESA/software fallback, and returns its arena backing. The source-inventory
test now checks the build recipe against all unconditional upstream units.

The R128, registry, shared xddx/nm/link/FPU, Savage, VESA, Mesa ownership,
complete Mesa/CCE and WGL gates passed again with the authorized caller sanitizer
environment. ViRGE/Mach64/tdfx native models and target audits passed again;
their 32-bit runtime parts remain SIGSYS sandbox exclusions, with exact lead
reruns in the report. H1 was not invoked. No remaining DDX implementation or
unresolved server-service interface is identified; the separate full-DRM lane
still owns expansion of AGP/IRQ/vblank/raw-DMA/flip admission. Lead integration
and physical qualification remain as described above.
