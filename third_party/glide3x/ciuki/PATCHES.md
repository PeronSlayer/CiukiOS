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

The authority adapter's `tdfx_port_napalm_begin/end` adds a caller-owned
mode snapshot around the same complete original `hwcSetSLIAAMode`. It captures
all modified readable PCI/IO controls (offsets from the original register
structures) and standard/extended VGA state before slave reset. Shared VGA
ports have exactly one enabled chip during each capture/restore. PCI STATUS
bits are excluded from command writes. Restore requires all chips idle with
both FIFOs disabled, restores output last and checks readable controls and
VGA data/selectors. Failed rollback retains valid state; a later independent
attempt may finish it. Command ports, including DRAM commands, are never
replayed as saved state. This is platform authority glue, not a replacement
SLI algorithm, and is not yet a production dual-chip renderer.

`generate_pack.py --check` checks the pinned minihwc.c hash and exact generated
view `gen/napalm_pack_upstream.c`. It keeps all nine complete original
`hwcCopyBuffer{8888,565,1555}{,Shifted,Dithered}` functions, scalar/MMX source
branches included (the kernel selects the scalar branch), and the complete
format/sample/dither dispatcher of `hwcAAReadRegion`. Caller-owned component
and output buffers replace the allocation/read/free platform steps; the
original per-chip readback remains the separate preceding transaction.
The offscreen source format replaces the desktop overlay query.

Listed source corrections in that compilation view:

- Unsigned `UINT32_MAX` replaces left-shifting signed -1 in the dither masks.
  Mask values and error diffusion are unchanged.
- Advance the end-of-line pointer only when another row remains. This avoids
  forming a pointer beyond the output allocation after the final row; visible
  bytes and row padding are unchanged.
- `hwcCopyBuffer1555Dithered` uses `rshift = 7 - aaShift`, as the original
  non-dithered 1555 path does. The original 8 shifted red into bits 11-15,
  rather than the format's 10-14, losing its low red bit and setting bit 15.

The adapter validates the source sums' actual sample range, integer-loop
bounds, strides, alignment, owned extents and input/output separation before
writing output. It does not impose a display-size cap. The exact upstream
row-spanning error diffusion and format dispatch remain in the copied bodies;
CiukiOS does not implement a second packing algorithm. Host tests use separate
integer pixel-format arithmetic over all source/target formats, sample counts,
dither settings and padded rows, plus atomic refusal cases. This closes the
packing dependency, not the production SLI submission/presentation bridge.


The private `tdfx_port_napalm_idle` entry exposes the mode transaction's
existing bounded raw proof independently of a mode change. The caller must
exclude every producer and own all register mappings. It checks every die's
STATUS and both FIFO enable/depth pairs with three stable idle samples,
clock-reversal/deadline/read limits and no writes. `tdfx/driver.c` now uses
it before granting a CPU/FIFO borrower, before reclaiming the desktop FIFO,
and before returning any relocated assignment. Failed proof retains all
claims and CPU exclusion. Partial-start cleanup first stops the master's
DDX FIFO; an enabled empty FIFO still belongs to that producer. This changes
only platform authority; the original Glide units and their hashes remain
unchanged.
