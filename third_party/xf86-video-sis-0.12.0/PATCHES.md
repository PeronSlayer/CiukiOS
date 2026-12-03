# xf86-video-sis 0.12.0 native port

`upstream/` is the complete, unchanged 67-file release. The archive is retained
beside it, SHA-256 `119d3f17d53c862ec4bf891ed696a6f1d32cdf8bd11d944a9f0ad24625333a5b`.
`SHA256SUMS` covers every extracted file; the host integrity gate also compares
every file byte for byte with the archive. Original notices stay in every file.

## Reproducible source views

`ciuki/generate.py` creates `ciuki/gen/` with exact single-match anchors and
original `#line` locations. All C/header files get a view so quoted includes
resolve to the same configuration. No pristine release file is edited.

| File | Exact change | Reason |
| --- | --- | --- |
| `init.c`, `SiS_SetCRT1FIFO_630` | Initialize `queuedata` to `FQBQData730` for SIS_730, otherwise `FQBQData`, before the existing graphics-mode branch. | Upstream initializes it only for ModeNo > 13h, then dereferences it unconditionally during text-mode LeaveVT. The host model exposed the NULL dereference; this selects the existing upstream table. |
| `sis_opt.c` | Guard `pSiS->loadDRI = TRUE` with `#ifdef SISDRI`. | Without the X DRI extension it otherwise partitions an unused X/DRI heap, reserving 8 MiB on the 16 MiB 300 fixture. The independent CiukiOS Mesa owner supplies its own heap. |
| `sis.h` | Disable `SISDUALHEAD` and `SISMERGED`. | One display owner, no second X screen or X desktop spanning. Original CRT2 mirror, panel, TV and bridge paths remain compiled. |
| `sis.h` | Remove `SIS_USE_BIOS_SCRATCH` definition. | Direct low-memory BIOS scratch access has no lease. The selected libpciaccess profile already excludes that branch. |
| `sis.h` | Disable `SISCHECKOSSSE`. | No kernel SIGILL/SSE probing. |
| `sis_memcpy.c` | Select the existing `#ifndef __GNUC__` portable-copy branch unconditionally. | Keep upstream libc copy implementation, omit SIMD assembly, signals and benchmarking; no register sequence changes. |

## Build and integration choices

`ciuki/config.h` selects the XAA, libpciaccess, non-Linux, non-X-DRI profile of
the pinned X server 1.7.7 interface. Linux sisfb open/ioctl probes explicitly
fail; allocations use the shared X heap; `sscanf` uses the shared decimal
`%d`/`%f` subset consumed by this profile. EXA is not selected; upstream XAA
provides the 300/315 acceleration. X DRI (`sis_dri.c`, conditional in the
original Makefile.am) is not linked: it is X protocol/DRI registration, not
the separately integrated Mesa/DRM SiS 300 owner. All 19 unconditional driver
C units from Makefile.am are compiled, including the complete output/UMA,
mode, Xv, utility, shadow, DGA and cursor source composition. Retaining these
sources does not advertise Xv/DGA/X protocol clients in CiukiOS.

`ciuki/sis_port.c/.h` supplies the shared server descriptor, admission for the
specified 300/315 PCI families, existing event wrappers, diagnostics, and
300-only lending to the existing Mesa owner. The driver owns chip sequences.
The shim only identifies upstream wait registers/ports for shared bounded
supervision (including the 315 ring read pointer's current write-pointer
answer on timeout). The retrace callback reports unavailable when the original
wait performed no status polling, and timeout when its watchdog or shared
time budget expires; these do not quarantine drawing. It does not implement
a second hardware engine.

`src/kernel/drivers/video/sis/build.py` links this composition with the shared
xddx sources and localizes every symbol except `sis_port_*`. Shared additions
are EDID parsing, PCI catalogue/checked configuration access, gamma registration,
mode lifetime/monitor checks, binary32 arithmetic, and portable math services;
see `docs/design/sis-ddx-port.md` and `docs/design/xddx.md`. pow/sin/cos are
the shared newlib selection (`xddx/build.py` `libm()`, fx-xddxinteg round 2;
formerly `xddx/math.c` over `third_party/jsvendor/libm.c`). The pristine server
parser is compiled once in the shared layer; `ciuki/config.h` maps this
driver's `xf86InterpretEDID` call to the copying helper in `xddx/edid.c`. `test_xddx.py` audits external symbols with `llvm-nm`
and actually links all six private port objects to detect collisions.

Kernel `sis/ddx.c` converts CiukiOS events and cursor bits/pixels. Resource,
marker, mapping, recovery, and DOS-provider glue remain platform services in
`register.c`/`modes.inc`. `engine.c` and `cursor.c` dispatch events rather than
retaining the retired donor register recipes. SiS 315 hardware 3D is not
implemented or advertised: the missing complete client is a separate lane.

### The 3D session's queue entries (fx-sis315, fx-sis315win)

Two later `sis_port_*` entries serve the SiS 315/330 3D session (`src/kernel/drivers/video/sis/sis315_3d_*.c`); both
write the DDX's own VRAM command queue through the unchanged SISVRAMQ macros of `src/sis310_accel.h`, so the shared
write pointer (`cmdQ_SharedWritePort`) stays the driver's, and neither syncs (the caller proves idle with
`sis_port_sync`, `SiSIdle`). No pristine file is edited.

- `sis_port_queue3d` (fx-sis315): whole 128-bit groups of a verified 3D stream (`SIS_WQINDEX`, `SiSUpdateQueue`,
  `SiSSetSwWP`, then `SiSSyncWP`).
- `sis_port_copy3d` (fx-sis315win): the copy of one video-memory surface to another per rectangle, the window present
  and the swap. The sequence is upstream's EXA copy for the 315/330, `src/sis310_accel.c` `SiSPrepareCopy` (lines
  1754-1801) once and `SiSCopy` (1803-1812) per rectangle, with GXcopy and the full planemask; the macros are those
  functions' own. EXA is not selected in this profile (XAA serves the desktop), and XAA's screen-to-screen copy cannot
  address a surface below the screen through the shared server (`xddx/server.c engine()` clips to the screen), so the
  EXA sequence, which takes the two pixmaps' offsets and pitches, is the upstream form for this copy. Upstream's own
  limit (no overlapping blits, its TODO) is a refusal; every argument is checked before the first queue write. The
  DDX's `CommandReg` shadow is restored afterwards (every XAA setup rewrites it first anyway). Evidence:
  `tests/host/sis_ddx_test.c` `plane_copy` (the consumed queue writes equal the macros', pixels, refusals, hang).
