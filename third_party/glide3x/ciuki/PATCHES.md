# Kernel compilation views of pinned Glide h5

Source: sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
Original source files and their `SHA256SUMS` entries are unchanged. The
generated views retain the 3dfx notice and the modification notice dated
2026-12-03 required by licence section 3.2(d). They retain the 3DFX GLIDE
Source Code General Public License; the MIT-labelled authority adapters
do not relabel the copied code.

`generate_napalm.py --check` verifies the original input hashes and exact
generated output:

- `minihwc/lin_mode.c`: its entire board section starting at `CFG_READ`,
  including `mapSlavePhysical`, `initSlave`, VGA mode capture/programming,
  and every enable/disable, digital/analog, one/two/four-chip SLI/AA branch
  of `hwcSetSLIAAMode`.
- `cinit/h3cinit.c`: complete `h3InitVga` and `h3InitResetAll`.
- `glide3/src/gsst.c`: complete `_grEnableSliCtrl` and `_grDisableSliCtrl`,
  including sample-count sharing and reversed compare masks for Y origin.
- `minihwc/minihwc.c`: complete `hwcReadRegion565`, `hwcReadRegion1555`,
  `hwcReadRegion8888`, `hwcAAReadRegion16`. Kernel compilation selects the
  original scalar branch (no MMX). LFB loads and memset use checked platform
  callbacks; offsets stay integers rather than fake pointers. The offscreen
  attachment supplies its format and raw-LFB stride explicitly, and uses
  the original per-chip accumulation path for 32-bit colour too (there is
  no scanout AA resolver for that target). The 16-bit initial X offset is
  corrected from x*4 to x*2. An owner-provided temporary BAR replaces the
  uninitialized memBase1[1] on a single-chip board. The adapter snapshots
  touched controls, checks the sample contributors for every scanline and
  performs independent rollback/readback after a latched access failure.
  Output and shift are published only after complete restoration. No
  draw, mode, configuration branch or supported sample count is removed.
  Trailing whitespace is normalized in the new reader compilation views;
  the original source bytes are retained unchanged in minihwc.c.

The platform header supplies only the fields these routines access and
routes configuration, I/O-register, port and 3D-register accesses through
checked owner callbacks. Physical addresses never become process pointers.
The map entry point requires reservation of the proposed decode ranges
before the first configuration write. It rejects address overflow and
unsupported mux combinations before writes. An atomic entry guard serializes
upstream statics; access failures latch and suppress subsequent callbacks.
PCI-room polls have a finite cap and a monotonic-clock deadline.

Production `tdfx/driver.c` now supplies the map routine's callbacks: all slave
register decodes and the common slave framebuffer decode are claimed before
PCI writes, original assignments are saved, and stop/failure rolls them back
before releasing claims. A failed rollback retains the mappings and leases.
The COMMAND register uses a 16-bit platform store to exclude W1C STATUS bits.
This connects slave resource ownership; it does not yet connect the mode and
render routines to dual-chip command execution or presentation.

Symbols from the original units have private `tdfx_napalm_up_*` names, then
the DDX partial link localizes everything except `tdfx_port_*`. The
`CFG_VIDEOCTRL*` macros cast each field operand to `FxU32`: the original
signed `0xff << 24` is undefined C; the unsigned cast retains the hardware
bits and permits UBSan. No branch or register value is removed.

`generate_texture.py --check` verifies the original input hashes and exact
generated output. It includes the complete original tables and
`_grTexTextureMemRequired` / `_grTexCalcBaseAddress` from `ditex.c`, and
`_grTexCalcMipmapLevelOffsetTiled` from `gtex.c`. Tables and routines have
internal linkage to coexist with the client Glide archive. The tiled
routine has an explicit tile-stride argument in place of its original
context lookup; its body, dimensions, parity and address calculations are
unchanged. The integer-only type environment supplies the original enum
values and the release build's disabled debug checks. The authority adapter
validates inputs before calling it.

These are standalone generated C/header units; no `.c` file is included.
`test_tdfx_napalm.py`, the DDX target gate, and `test_mesa_tdfx.py` check
linkage/exports and duplicate external symbols against the client archive.

The board entry points are a ported programming primitive. Production slave
leases, transaction rollback, dual-chip command delivery and resolved present
are still required before the driver can call them. Their host test does not
claim that the currently running Mesa DRI path uses two chips.
