# Trident Blade 3D command grammars (fx-tridentxp round 2)

Status: working specification derived for interoperability, 2026-11-28. Every item names its evidence.
Items that neither a capture nor the disassembly settles are exact-chip items in the hardware-support
ledger (`display.trident.blade` and `display.trident.xp`, `scripts/hwledger.py`). Round 1 of this lane
(the VIA VT8601A register manual for the CyberBlade i1) is recorded in `gpu-historical-ports.md`,
"Round 17"; this document supersedes its encodings where Trident's own driver differs.

## Legal basis and method

Owner decision 2026-11-28 (directive `fx-tridentxp`, Round 2; given for SiS 315 and applied to every family
without a public 3D grammar): the command grammar is derived from the vendor's own Windows OpenGL driver for
interoperability, under EU Directive 2009/24/EC art. 6 (decompilation for interoperability) as implemented in
Italy by art. 64-quater of Law 633/1941. Only the information needed to drive the chips from CiukiOS is recorded
here; no vendor code, table or string is copied into the tree. The driver files are the owner's driver pack
(`third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)/`, ignored by git, never committed or
redistributed); they run only inside the host capture harness.

| File (pack path) | Role | SHA-256 (as in the pack; expanded where compressed) |
| --- | --- | --- |
| `UIU/tridicdp.dll` (= `Driver/D/TRIDICDP.DLL`) | Blade 3D OpenGL ICD (SGI sample implementation core, renderer string "Blade 3D") | `7a740e47053a7b70ca0f5efc3509e5a5eef98010f72fd25dc7580a0afdff5920` |
| `UIU/trid3d.dll` (= `Driver/D/TRID3D.DLL`) | its Windows 2000 display driver | `dca1e6f17c0b55f8d01193c623792c298170f4da3a8fe9083e40907fd6c77b48` |
| `UIU/trid3dm.sys` (= `Driver/D/TRID3DM.SYS`) | its miniport (device IDs 9880, 8400, 8500) | `40014581f017f7c71eb89439b22c325fbc5725b7aeacc88fb4a7d88e11304471` |
| `UIU/tridicdf.dl_` (SZDD) | Blade XP OpenGL ICD ("Blade XP", "Blade XP/AGP") | `dd90618688fa7cd5ea6acce5d08290dc8ac4a3b9fd25e8e0abe7b60ed7369c27`, expanded `5cd9d8dc6bb6461cc2369ce0ecc5921bfacbfb62129f182e563325d31d2c1006` |
| `UIU/tridxp.dl_` (SZDD) | its Windows 2000 display driver | `9bcb0b481cb30b72a9dbce195e7c1472bad7af3cf9be162568f79b6d3f5d2252`, expanded `fc94037db5b1a88db9a8da763929d02a0765026f05453ac092c7c952526cad81` |
| `UIU/tridxpm.sy_` (SZDD) | its miniport (Blade3D, i7, i1, Ai1, XP, XPAi1, XP4, XP5 names) | `65574d9b4195bcf84cdff29ebd050a325f25fea201813829dc8ed65c23a89b60`, expanded `b60f762bec47a025ed31f616c809ab3545dd792bb34208be1a1d884158446185` |

**Dynamic analysis.** `tests/host/trident_vendor/` is an i386 PE loader with Win32 shims (adapted from the
fx-i740 harness; Windows 2000 `GetVersionExA`, TLS at TEB+0x88, MSVCRT wrappers including the x87 `_ftol` and
`_CIpow` conventions, DirectDraw objects with the DirectX 5 DDK surface records). GDI `ExtEscape` is the only path
from either ICD to the engine; the harness answers it as the display driver would and records every command buffer.
It drives GL scenes through the ICD dispatch table (`capture.c`: clear, triangle, flat, depth, blend, blendall,
alpha test, funcs, monofuncs, fog, texture, perspective, strip, lines, points, cull, scissor, stipple, colour mask,
dither, line stipple, monofuncs: the Z/alpha functions with one colour per triangle); `-bpp=32 -z=24|32` give the 32 bpp
and 24/32-bit Z pixel formats (C:pz24, C:pz32 for the Blade depth scene, C:fz16/24/32 for the XP).
`tests/host/test_trident_vendor.py` reruns everything when the pack is present, decodes
every stream with `decode.py` (which refuses any word it cannot place) and compares the CiukiOS builders with the
vendor records. **Static analysis**: `llvm-objdump` (LLVM 23.1.5) of the six files. Evidence tags: **C:scene** = a
capture of that scene; **D:file:addr** = disassembly at that image address (`tridicdp`/`tridicdf` base 0x69000000,
`trid3d`/`tridxp` base 0x10000).

## Which chips carry which engine

| Engine | PCI IDs (1023:) | Evidence |
| --- | --- | --- |
| **Blade** (GEbase 0x2100 3D registers) | 9880 Blade3D, 8400/8420 CyberBlade i7(D), 8500/8520 CyberBlade i1(D), 8600/8620 CyberBlade Ai1(D) | The Blade 3D package's miniport lists 9880, 8400, 8500 (D:trid3dm.sys device table) and its single ICD has one grammar (no device query: the ICD's only escapes are 7, 3, 9, 8, D:tridicdp:6901ae66..6901b064). X.Org `trident_driver.c:3664-3677` drives all seven IDs through the same Blade 2D engine (`blade_xaa.c`). The VT8601A manual documents the register set for the i1. The DSTN (8420, 8520) and Ai1 (8600, 8620) identity of the 3D engine is an exact-chip item. |
| **XP** (0x2c00 3D registers, command DMA) | 9910 BladeXP, 8820 CyberBlade XPAi1 | The XP ICD's 2D clears use the XP 2D engine registers 0x2124..0x215c (C:clear, escape path) that X.Org `xp_xaa.c` uses for exactly BLADEXP and CYBERBLADEXPAI1 (`trident_driver.c:3685-3688`). The ICD has one grammar: its capability escape returns flags, not a chip ID (D:tridicdf:69010bd0, uses at 6900d091..). |
| none admitted | 2100 XP4, 2200 XP5 | X.Org uses a third 2D engine for them (`xp4_xaa.c`); no 3D evidence. |

## Blade engine

### Transport (D:trid3d:0x51924, 0x51b20, 0x51bd0; D:tridicdp:6901ae31, 6901ae66)

- The ICD fills a 64 KiB user buffer (allocated with 4 extra bytes; the dword at buffer+0x10000 holds the end
  pointer) and hands it to escape 0x1100, sub-command 3: input `{3, 0, -, -, context, buffer, flags}` (28 bytes),
  output 8 bytes. Sub-command 7 opens a context (output: handle), 8 closes it, 9 waits for idle.
- The display driver walks the buffer as **(offset, value)** pairs written to MMIO GEbase (0x2100) + offset, except
  offset **0x3c** (primitive type): the value goes to 0x213c, the next dword's bits 15-0 give n - 1, and n vertex
  dwords are written to 0x2140, 0x2144, ... in order; when n is even one pad dword follows (qword alignment of the
  buffer). Nothing else is interpreted. This is a CPU (MMIO) path, no command DMA.
- Flags 1 then waits until `0x2120 & 0xf8800000 == 0`; sub-command 9 does the same (the vendor idle test).

CiukiOS does not use the burst form: its records are explicit (register, value) pairs with the vertex words at
0x2140 upward, which is what the display driver turns the burst into.

### Registers and encodings (C: all Blade scenes)

Where the VIA VT8601A rev. 1.82 manual (round 1) and the vendor ICD differ, **CiukiOS follows the vendor**:

| Item | VT8601A text | Vendor ICD | Evidence |
| --- | --- | --- | --- |
| Drawing command opcode (0x2144 bits 31-28) for a polygon | 1011/1110 "Trapezoid/Polygon", 01xx reserved | **0101** (`0x500d0301` and the same with enables); fills 0010 (`0x200d0008`), RE lines/points 0100 | C:triangle, C:depth, C:cleardepth, C:lines. X.Org `blade_xaa.c:363,709,855` uses 1110 for **screen blits** and 0010 for fills, so the manual's 1110 polygon would be a blit. |
| Setup attribute 0x2130 bit 3 (sub-pixel precision) / bit 6 (Z normalisation) | either | bit 3 always **on**, bit 6 always **off** | every C:* |
| Z coordinate | float, range not stated | **buffer units**: window Z x 0xffff00 for a 16-bit buffer, x 2^23 for a Z in a 32-bit slot | C:depth (z16: 12582720 = 0.75 x 0xffff00), C:pz32 |
| Z function 0x214c bits 6-5 | bit 6 test alpha, bit 5 "Z write: 1 enable" | **00 write, 01 no write** (`glDepthMask(GL_FALSE)`), **10 write where the alpha test passed** | C:depth (0x03, 0x04, then 0x24 after `glDepthMask(0)`), C:monofuncs (0x40..0x47 with alpha test, 0x27 with the mask off) |
| Alpha test | 0x2180 function/reference, 0x2144 bit 25 | also turns the blend unit on (bit 23) with factors ONE, ZERO; reference bits 2-0 **clear** (0.5 -> 0x78, 0.25 -> 0x38, 0.125 -> 0x18) | C:alphatest, C:monofuncs |
| Alpha function without alpha test | - | 0 | C:blend (`0x00800054`) |
| Texture function 0x2150 bits 31-22 / boundary 0x21ac | Max U / Max V, map shift, cache bit | **Max U = 2^TRX - 1, Max V = 2^TRY - 1**, min 0, map shift (bit 5) on, cache (bit 6) off: `0x03c0000a`, `0x03c00020` for 16x16 | C:texture |
| Texture colour function 11 | reserved | used for `GL_DECAL` (alpha function 01); **admitted in round 3** as GL 1.1 DECAL (texel over fragment by texel alpha, fragment alpha) | C:texture (second quad) |
| Texture control 0x21a0 bit 22 (minify bilinear) | with mipmaps | set **without** mipmaps for `GL_LINEAR` minification; admitted in round 3 (the kernel verifier already allowed it) | C:texture (second quad, `0x20506044`) |
| Destination | Stride/Buffer Base 0..3 (0xb8..0xc4) | base 2 (0xc0) with surface IDs 2; same encoding as base 0 | C:triangle (`0x20812c00`) |
| Primitive type | full/partial vertices, null, last | full triangles `0x40200000`; strip continuation `0x40000000` (one vertex); a closing record `0x50200004` (last, draw-on-overflow) with a degenerate triangle | C:triangle, C:texture, C:strip |
| Fog | 0x2144 bit 21, vertex fog byte | not used: the ICD blends each vertex colour toward the fog colour on the CPU, `c' = f c + (1 - f) fog` per RGB channel with the per-vertex factor f, alpha kept. `test_trident_vendor.py test_blade_cpu_fog` checks the 12 vertex colours of C:fog, C:fog2, C:fogexp, C:fogexp2 against the XP ICD's factors for the same scenes (+-1). CiukiOS does the same (round 3, untextured primitives only) | C:fog, C:fog2, C:fogexp2 |
| Setup limits (p.110: below 64x128, deltas below 128) | documented | the ICD sends triangles with colour deltas of 255 (red/green/blue vertices) | C:triangle, C:depth |

Unchanged from round 1 and confirmed by the captures: vertex order (colour, W, U, V, Z, X, Y), U/V in texels,
W = 1 in ortho, Z surface 0x21d8 (bit 30: 32-bit slot, stride in 8-pixel units, base in qwords), destination
encoding (format bits 31-29: 1 = 16 bpp, stride, qword base), texture control 0x21a0 layout (texel depth 6 = 4444
chosen by the ICD for `GL_RGBA` in a 16-bit mode), blend factor tables of 0x2180 (`0x54` = SRC_ALPHA,
ONE_MINUS_SRC_ALPHA; `0x11` = ONE, ONE), texture level base 0x21dc (absolute frame-buffer byte offset).

**CiukiOS record (unchanged shape, new encodings).** Destination base 0, clip, command `0x50080001 | Z<<26 |
ATEST<<25 | TEX<<24 | BLEND<<23` (blend also set with alpha testing), Z block (0x21d8, 0x214c with the Z-write mode
above), alpha/blend block (0x217c, 0x2180 with the reference masked to bits 7-3), texture block (0x21a0, 0x21a4,
0x21ac = Max V | 0x20, 0x2150 = Max U | functions, level bases), attribute (`1<<28 | 8` plus Z/texture/W), type
`0x50200002`, three vertices with Z scaled to buffer units. `tests/host/test_trident_vendor.py` checks that, for
every vendor triangle within the setup limits, the CiukiOS record equals the vendor's register values and vertex
dwords field by field (11 records; the 17 others exceed the manual's setup limits and stay on Mesa's software path).

### Idle

`trid3d.dll` waits for `0x2120 & 0xf8800000 == 0`. CiukiOS keeps the i1's stricter VT8601A test (northbridge
command list and AGP channels idle, `0x2120 & 0xfe800000 == 0`) for 8500 and uses the vendor test for the other
Blade-engine IDs (`trident/driver.c`, `dri_idle_sample`); the per-word FIFO poll (p.113, `0x2120 & 0x02800000`)
applies to the whole engine.

## XP engine

### Transport (D:tridicdf:69010d60..69010fff; D:tridxp:0x8676c, 0x86440, 0x86510, 0x862f0, 0x863c0, 0x869d8)

- Escape 0x1100 sub-commands of the XP pair: 18 capability flags (output `{flags, ..}`), 7 open, 8 close, 12 map
  the command-DMA area into the process (the display driver obtains it from its miniport with IOCTL 0x232444;
  output +8 bus base, +0x10 linear base, +0x20 size of two halves), 17 kick a span `[start, write)` of that area,
  3 the same 64 KiB escape buffer as the Blade (absolute MMIO offsets, the driver waits for idle before **every**
  pair: D:tridxp:0x86440), 13 unmap.
- 3D primitives are only sent through the DMA area: with sub-command 12 refused the ICD draws nothing (C:triangle
  with the mapping refused).
- **Kick** (D:tridxp:0x86510): pad with `0xff800000` to the next 16 bytes (16 more bytes when already aligned),
  prove idle twice, then `0x236c := 0x10000000`, `0x234c := (qwords - 1) << s` with s = 13 when the value at
  device-extension +0x130 (the chip revision) is below 0x10, else 10, `0x2350 := bus address`, `0x2354 := 0`,
  `0x2368 := 0xa0001` (AGP) or `0xa0000`.
- **Idle** (D:tridxp:0x862f0, 0x863c0): five consecutive reads with `0x2370 & 0x100` clear (DMA engine) and
  `0x2800 & 0x80000001 == 0x80000001`, then `0x2800 & 0xff == 0xff`.

### Command words (C: every XP scene; `decode.py` places every dword of every capture)

| Word | Meaning |
| --- | --- |
| `0x7f88000f \| ((reg - 0x2000) / 4) << 4`, value | write `value` to register `reg` (C:clear: the same values the escape path writes as absolute pairs) |
| `0xffc00000 \| format` | primitive format: bits 17-16 set; 0x8000 Z, 0x4000 W, 0x2000 ARGB, 0x1000 fog factor, 0x0c00 one U/V pair; low byte 0x20 triangles, 0x10 lines, 0x00 points. Vertex order X, Y, [Z], [W], [ARGB], [fog], [U, V]. The low 20 bits equal the value the recovered Mesa XP unit writes to MMIO 0x2818 (`0x0003a020`). |
| `0xffe00000 \| draw`, vertices | primitive: `0x8081` all vertices new (points 1, lines 2, triangles 3 vertices); without bit 15 one vertex replaces a slot (strips: `0x7081`, `0x3881`); lines `0x88081`; bit 20 (`0xfff...`) with line stipple |
| fog dword (format bit 0x1000) | after ARGB: the per-vertex fog blend factor in bits 31-24 (0xff = no fog), bits 23-0 zero: C:fog (0x80 at f = 0.5), C:fogexp (0xc7 = exp(-0.25)), C:fog2 (0xdb), C:fogexp2 (0xaf) |
| `0xff800000` | pad |

Z values are window Z in [0, 1] (C:depth: 0.75, 0.5, 0.25); X/Y are window coordinates with the ICD's -0.5
pixel-centre offset and Y flipped (C:triangle). Lines and points carry x and height - 1 - y of the GL window position
without the offset: GL (10, 10) is (10, 53) and the line (4, 4)-(60, 40) is (4, 59)-(60, 23) in a 64x64 window
(C:points, C:lines; integer positions only).

### State registers

| Register | Fields | Evidence |
| --- | --- | --- |
| 0x2c00 | `0x11` | C:triangle, C:fz16/24/32 |
| 0x2c04 enables | base `0x028400c0`; bit 0 dither, 1 blend, 2 fog, 8/10 texture unit, 15 alpha test, 19 Z write, 20 Z test | C:dither, C:blend, C:fog, C:texture, C:alphatest, C:depth |
| 0x2c24 | Z base (byte offset) | C:depth |
| 0x2c28 | bits 31-29 Z function (GL order NEVER..ALWAYS), bit 17 32-bit Z, bits 15-0 Z pitch in bytes | C:funcs, C:fz32 (`0x60020100`); a packed 24-bit Z uses pitch 3 x width (C:fz24) |
| 0x2c34 | bits 31-29 alpha function (GL order), bits 23-16 reference = round(ref x 255) | C:alphatest, C:funcs |
| 0x2c3c | source factor << 16 \| destination factor; codes ZERO 0, ONE 0x4100, SRC_COLOR 0x0420, ONE_MINUS_SRC_COLOR 0x4520, SRC_ALPHA 0x0820, ONE_MINUS_SRC_ALPHA 0x4920, DST_ALPHA 0x0c40 (derived: every one-minus code is its base \| 0x4100), ONE_MINUS_DST_ALPHA 0x4d40, DST_COLOR 0x1040, ONE_MINUS_DST_COLOR 0x5140, SRC_ALPHA_SATURATE 0x1500 | C:blend, C:blendall |
| 0x2c0c / 0x2c10 / 0x2c14 | fog colour (ARGB: `glFogfv(GL_FOG_COLOR, {0.125, 0.75, 1, 0.5})` -> `0x8020bfff`) / fog start (float) / linear scale `1/(end - start)` (float; not written for EXP, 0 in a new context) | C:fog (`0x3f800000` for 0..1), C:fog2 (start 0.25 -> `0x3e800000`, end 2 -> `0x3f124925`), C:fogexp2 |
| 0x2c50 / 0x2c54 | colour base (bytes) / `0x0c000000 \| format << 16 \| pitch bytes`, format 0x11 RGB565, 0x33 ARGB8888 | C:triangle, C:fz16 |
| 0x2c80 / 0x2c84 | clip: `0x20008000 \| top << 16 \| bottom` / `left << 16 \| right` (bottom and right exclusive) | C:triangle, C:scissor |
| 0x2c94 | write mask: `0x00f8fcf8` all channels of RGB565, `0xffffffff` 32 bpp; `glColorMask(1,0,1,1)` -> `0x00f800f8` | C:triangle, C:colormask |
| 0x2cbc / 0x2cc0 | indexed table load (stipple/pattern) | C:triangle (context set-up), C:stipple |
| 0x2d00..0x2dd8 | texture unit (format, size, filters, base 0x2d50, ...) | C:texture (not decoded field by field: not admitted) |
| 0x2c8c, 0x2c04 bit 11 | line stipple: pattern << 16 \| factor (`glLineStipple(2, 0xf0f0)` -> `0xf0f00002`), with draw bit 20 | C:linestipple (not admitted) |
| 0x2cbc/0x2cc0, 0x2c04 bit 12 | polygon stipple: table 3 loaded as 32 rows (C:stipple; row order and bit order are ambiguous with the captured symmetric pattern: not admitted) | C:stipple |

The recovered Mesa XP unit (round 1's colour quad) used `0x2c24 = offset | 0x100000` and `0x2c28 = 0xe0000000 |
pitch` for a 32-bit Z; the shipped driver uses bit 17 of 0x2c28 and the plain offset. CiukiOS follows the shipped
driver for the new records; the old 23-pair MMIO record is unchanged.

**CiukiOS record** (`sdk/mesa-historical/trident_xp.c`, verifier `historical/trident_xp_verify.c`): 0x2c50,
0x2c54, 0x2c80, 0x2c84, 0x2c94, 0x2c04 (dither off), [0x2c24, 0x2c28], [0x2c34], [0x2c3c], [fog: 0x2c0c, 0x2c10,
0x2c14], format, draw, then three vertices X Y [Z] ARGB [fog] for a triangle (`0xffe08081`), two for a line
(format low byte 0x10, draw `0xffe88081`) or one for a point (format low byte 0x00, draw `0xffe08081`). Round 3:
`test_trident_vendor.py` checks that the builder reproduces word for word, from the same state, all 47 vendor records
of the colour, Z, alpha, blend, scissor, line, point and fog scenes (C:fog, C:fog2, C:fogexp, C:fogexp2).

## Round 3 admissions (fx-tridentxp round 3, 2026-11-29)

Two capture scenes were added to the harness (`capture.c` C:fog2: linear fog start 0.25, end 2, colour (0.125, 0.75,
1, 0.5); C:fogexp2: the same with `GL_EXP`, density 0.75) to pin 0x2c10/0x2c14. Admitted from the vendor's own
sequences, each in builder, kernel verifier, chip model and Mesa glue:
- **XP lines and points** (one pixel; wide, smooth, stippled, attenuated and sprite variants stay on Mesa's software
  path): upstream's empty `trident_draw_point`/`trident_draw_line` slots now emit the vendor records; the glue moves
  Mesa's window position (upstream `tridentCalcViewport`: x + 0, h - y + 0.125) to the vendor's (x, h - 1 - y).
- **XP fog**: Mesa's tnl per-vertex blend factor (upstream's FOG emit format puts it in the specular alpha) into the
  fog dword; 0x2c0c/0x2c10/0x2c14 from the GL fog state as the vendor computes them. An upstream defect blocked this:
  `_TRIDENT_NEW_VERTEX` lacks `_NEW_FOG`, so the fog emit format was never selected after `glEnable(GL_FOG)` (a
  CiukiOS change to `trident_context.h`, PATCHES.md).
- **Blade fog**: the vendor's CPU blend of the vertex colours, untextured primitives only (GL fogs after texturing).
- **Blade DECAL** (colour function 3, alpha function SOURCE; RGB/RGBA textures only, OpenGL 1.1 table 3.18) and
  minify bilinear without mipmaps for `GL_LINEAR`.

Not admitted (evidence insufficient or not decoded): Blade lines/points and specular, polygon and line stipple on both
engines, the XP texture unit, strip continuation words (Mesa's strips already reach the engines as independent
triangles), packed 24-bit Z.

## Execution in CiukiOS

- Blade engine: copied register pairs, whole-stream verifier, record-ordered MMIO executor with the FIFO poll
  (`historical/trident_submit.c gpuhist_trident_dma_submit`), admitted for every Blade-engine ID. Round 3 (lead
  decision 1): the setup limits are not a gate (the vendor sends larger triangles; a stalled engine is the contained
  fault).
- XP engine (round 3): the stream is uploaded into a granted DRI1 buffer, snapshotted by the core into DMA storage only
  the kernel writes, verified there, padded in place and run with the vendor kick and idle
  (`gpuhist_trident_xp_dma_submit`, `historical/trident_xp_dma.c`): length shift 13 below PCI revision 0x10 else 10,
  0x2368 bit 0 clear (a PCI bus-master buffer), PCI bus mastering enabled through the shared service at session open.
- One owner and one DRM frontend for both engines (private DRM id 21, `trident/trident_3d_drm.c`); the Mesa module
  `ciukigl-trident.dll` (opengl32 family 21). Details: `docs/design/gpu-historical-ports.md` "Round 17c".

## Exact-chip items

1. Polygon opcode 0101 on 8500/8520/8600/8620 (seen from the Blade 3D ICD, whose package lists 9880/8400/8500).
2. Z-write mode polarity of 0x214c bits 6-5 (vendor vs manual).
3. Z units: 0xffff00 and 2^23 scales; the packed 24-bit Z the ICD allocates for a 24-bit pixel format (C:pz24,
   C:fz24) is not used by CiukiOS.
4. Alpha reference precision (bits 2-0 ignored?).
5. Setup limits: the vendor exceeds the manual's limits; CiukiOS follows the vendor (lead decision 2026-11-28, round 3).
6. XP: length shift 13 vs 10 by revision (CiukiOS: the PCI revision, below 0x10 → 13); `0x2368` bit 0 clear for the
   PCI bus-master buffer CiukiOS uses; base/pitch ranges
   (CiukiOS: bases below 8 MiB, pitch up to 8192 bytes in 16-byte units, 2047 x 2047).
7. XP Z storage (round(z x 0xffff) / round(z x 0xffffff) in the chip model).
8. XP texture unit 0x2d00..0x2dd8, stipple, strip continuation words: decoded as words, not admitted.
9. Blade DECAL as texture colour function 11 (reserved in the manual): admitted in round 3 with GL 1.1 DECAL semantics;
   minify bilinear without mipmaps (vendor).
10. XP lines/points (round 3): the pixel a non-integer position lights, the end-pixel rule and the interpolation along
    a line (only integer positions were captured).
11. XP fog (round 3): the engine is taken to blend RGB toward 0x2c0c by the interpolated per-vertex factor, alpha kept;
    what 0x2c10/0x2c14 do when the vertex carries a factor is unknown (CiukiOS writes them as the vendor does). Blade
    fog is the vendor's CPU blend of the vertex colours (exact only at the vertices).
12. Blade lines and points: the ICD sends rasterization-engine records (opcode 0100, target 00 of 0x213c) with
    edge-walk parameters it computes itself (C:lines, C:points, C:linestipple); their fields are not decoded, so they
    stay on Mesa's software path. Blade polygon stipple draws nothing in hardware (C:stipple: no primitive emitted).

Documents only the owner could provide: Trident's CyberBlade XP/XP4/Blade3D programming manuals; a register
trace of the vendor driver on a real 9880/8500/9910.
