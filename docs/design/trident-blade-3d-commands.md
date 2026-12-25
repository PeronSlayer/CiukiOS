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
| `0xffe00000 \| draw`, vertices | primitive: `0x8081` all vertices new (points 1, lines 2, triangles 3 vertices); without bit 15 one vertex replaces a slot (strips: `0x7081`, `0x3881`, round 4); lines `0x88081`; bit 20 (`0xfff...`) restarts the line stipple (round 4) |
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
| 0x2d00..0x2dd8 | texture unit (format, size, filters, base 0x2d50, ...): round 4 decodes the fields the captures move ("XP texture unit") | C:texture, `tex:` (not admitted) |
| 0x2c8c, 0x2c04 bit 11 | line stipple: pattern << 16 \| factor (`glLineStipple(2, 0xf0f0)` -> `0xf0f00002`), draw bit 20 restarts it (admitted in round 4) | C:linestipple, `line:..:3:a5c3`, `slines:` |
| 0x2cbc/0x2cc0, 0x2c04 bit 12 | polygon stipple: table 3, entry k = GL row 31 - k, first byte in bits 31-24 (admitted in round 4) | C:stipple, `pstip:inc`, `pstip:one` |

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

Not admitted in round 3 (evidence insufficient or not decoded): Blade lines/points and specular, polygon and line
stipple on both engines, the XP texture unit, strip continuation words, packed 24-bit Z. Round 4 below closes most of
them.

## Round 4 admissions (fx-tridentxp round 4, 2026-11-29)

New parametric capture scenes (`capture.c`; the scene parser now uses `strtok_r`, so several scenes run in one
invocation): `line:x0:y0:x1:y1:argb0:argb1[:factor:pattern]`, `slines:` (a two-segment `GL_LINE_STRIP`),
`point:x:y:argb`, `zline:`, `ztri:`, `pstip:inc|one` (distinctive polygon-stipple masks), `stripn:N`, `fann:N`,
`specular`/`speculartex` (OpenGL 1.1 lighting with a specular material), `clearsc:x:y:w:h:c|z|cz` (scissored
clears), `clearmask`, and state steps (`enable:`, `disable:`, `shade:`, `lw:`, `ps:`, `depthfunc:`, `depthmask:`,
`blendfunc:`, `alphafunc:`, `boundtex:`). The VIA VT8601A rev. 1.82 manual (SHA-256 `fc68d3f4...6978`, pages
105-133) defines the fields the Blade records use; Trident's ICDs show which ones they use and how.

### Blade rasterization-engine lines and points

| Item | Encoding | Evidence |
| --- | --- | --- |
| Command 0x2144 | opcode 0100, opaque, clip: `0x40080001` \| Z/alpha-test/blend bits; a style line sets bit 27 and clears bit 19 (transparent source, which p.128 requires for shaded or Z lines): `0x48000001` | C:lines `0x400d0301`, C:linestipple `0x48050301` (the vendor's surface 2 and dither/lit bits aside); p.126 |
| Attribute 0x2130 | colour (28), sub-pixel (3), Bresenham walking (0); Z (31); flat (5) for a flat line and for every point | `line:`, `zline:` (`0x90000009`), `shade:flat,line:` and `point:` (`0x10000029`); p.118 |
| Type 0x213c | RE target (31-30 = 00), last (28), major-edge parameters present (25), line opcode (27-26 = 00), end coordinate of the major axis in 12.4 (15-0) | `0x120003c0` for (4,59)-(60,23); p.119 |
| DW0 | start: major axis in 31-16, minor in 15-0, 12.4 with fraction 0 | (4,59)-(60,23): `0x004003b0`; p.120 (YS/XS with the swap bit) |
| DW1 | 31 major axis decreasing, 30 minor decreasing, 29 swap (x-major), 28-16 = 2(dmaj - dmin), 12-0 = -2 dmin (13-bit two's complement) | the eight octants of `line:` (`0x60281fb8`, `0x20700000`, `0x80700000`, `0x80281fb8`, `0xa0281fb8`); p.120 |
| DW2 | 28-16 = dmaj - 2 dmin (initial error), strip length 0 | `0x1ff00000`, `0x00380000`; p.120 |
| Colour | initial ARGB, then (X, Y) gradient pairs for blue, green, red, alpha in 20.12: X (minor) 0, Y = the change per major step; a flat record has the initial value only | `line:4:4:60:40:ffffff00:ff00ffff`: B `0x48db` = 255/56 x 4096, R `0xffffb725`; p.121 |
| Z | initial, X gradient 0, Y gradient, minimum threshold 0, maximum threshold `0xffffffff`; 25.7 fixed point of the setup engine's buffer units (16-bit: z x 0xffff00 x 128) | `zline:` 0.75 -> `0x5fffa000`, gradient `0xfedb6ede`; p.121 |
| Point | DW0 start, DW1 = DW2 = 0, type end = start + 1, flat colour | `point:` `0x035000a0`, `0x12000360` |
| Style 0x216c | step - 1 in 23-16, mask in 15-0 (bit 0 = first pixel); writing it restarts the count; plain lines write 0 | C:linestipple `0x0001f0f0`, `line:..:3:a5c3`; p.128 |
| Wide lines | one record per minor-axis offset from -((w - 1) >> 1) (w = 2: 0, +1; w = 3: -1..+1; w = 4: -1..+2) | `lw:2`, `lw:3`, `lw:4` |
| Placement | x and height - 1 - y of the **truncated** window position; a 45-degree line is walked along y | `line:4.25:4.75:60.5:40.5`, `point:10.75:10.25`, `line:4:4:36:36` |

The ICD's start colour is its truncated 8-bit colour (1.0 becomes 254 in a 16-bit mode) while its gradient comes from
the float colour; CiukiOS builds both from Mesa's 8-bit colours (`test_trident_vendor.py` compares within 1.5 colour
units over the line). Point sizes above one: the Blade ICD sends one column record per x with a range one row longer
than the point (`ps:3`: rows 52-55 for a 3-pixel point), so they stay on Mesa's software path; the XP ICD sends a
grid of one-pixel points.

### Strips and fans (both engines)

- Blade (VT8601A p.117: bit 21 full vertices, bits 20-19 the working vertex the new one replaces): the first triangle,
  then one partial record per vertex; slot 0, 1, 2, 0, .. for a strip and 1, 2, 1, .. for a fan (C:strip,
  `stripn:8`, `fann:7`). The vendor ends a batch with a separate last record; CiukiOS marks the final partial record
  last, which p.117 documents ("stops after it is finished processing a triangle with L = 1").
- XP: after a triangle (`0xffe08081`), one draw word and one vertex per further vertex: `0xffe07081` and `0xffe03881`
  alternating for a strip (fourth vertex `0x7081`), `0xffe03881` for every fan vertex (`stripn:8`, `fann:7`). Bits
  14-13 and 12-11 read as the source slots of the new first and second vertex (01 = a, 10 = b, 11 = c; the third is
  the new vertex): 0x3881 keeps (a, c), 0x7081 (c, b), the only reading under which the vendor's strip and fan orders
  give GL's triangles.

### Stipple (XP) and polygon stipple

- XP line stipple: 0x2c04 bit 11, 0x2c8c = pattern << 16 | factor (`line:..:3:a5c3` -> `0xa5c30003`); draw bit 20
  restarts the pattern: the vendor sets it on the first segment of a line strip and on independent lines, not on the
  second segment (`slines:`: `0xfff88081`, then `0xffe88081`).
- XP polygon stipple: 0x2c04 bit 12 and table 3 through 0x2cbc (`0x00030000`, entry 0) and 32 writes to 0x2cc0; entry
  k is GL mask row 31 - k with the row's first byte in bits 31-24 (`pstip:inc`: first entry `0x7d7e7f80`, last
  `0x01020304`; `pstip:one`: only the last entry, `0x80000000`). The load does not depend on the window height
  (`-size=64x50`, `64x33`, `40x64`).
- The Blade ICD emits nothing for a stippled polygon (C:stipple): Mesa's software path, as before.

### glClear

- Blade (C:clear, C:cleardepth, `clearsc:`): 0x2180 `0x00800000` (alpha write in 16-bit modes), destination,
  foreground 0x2160 (replicated in 16-bit surfaces), command `0x200d0008` (opcode 0010 with a constant source, no
  clipping; X.Org `blade_xaa.c` uses the same fill opcode), corners 0x2108/0x210c (inclusive, `y << 16 | x`). The
  scissor box is the rectangle (`clearsc:4:8:32:16` -> `0x00280004`, `0x00370023`). A masked colour clear emits
  nothing (`clearmask`).
- XP (the same scenes; also upstream Mesa `trident_state.c tridentDDClear` and X.Org `xp_xaa.c` solid fill): through
  the command DMA, 0x2150 pitch bytes << 18 | base >> 4, 0x2138 x << 16 | y, 0x2140 w << 16 | h, 0x2128 `0x4000`
  (solid fill), 0x215c `0xffffffff`, 0x2158 colour, 0x2124 `0xf0010102` (16-bit; `0xf0010202` 32-bit), then
  `0x2140 = 0x00010001` and 0x2124 twice more.
- Z values: the ICDs truncate (`clearsc` ClearDepth 0.5: `0x7fff7fff`, `0x7fffffff`).

### Specular

With OpenGL 1.1 lighting and a specular material (`specular`, `speculartex`), both ICDs send the lit colour in the
primary vertex colour: no Blade attribute bit 27 (specular parameter) and no XP specular word. Mesa computes the same
colour; `GL_SEPARATE_SPECULAR_COLOR` (OpenGL 1.2, which the ICDs do not offer) stays on Mesa's software path.

### XP texture unit (decoded field by field, not admitted)

Superseded by "Round 5 admissions" below (the harness then lacked mipmap chains, which hid the level bases and bits
31-28 of 0x2d30).

`tex:ifmt:WxH:min:mag:wraps:wrapt:env:0:levels` scenes on `tridicdf.dll`, one register changed at a time (baseline:
GL_RGBA 16x16, NEAREST/NEAREST, REPEAT, GL_MODULATE, one level, 16-bit mode):

| Register | Baseline | What changes it (capture) | Reading |
| --- | --- | --- | --- |
| 0x2c04 | bits 8 and 10 set | every textured scene | texture unit enables |
| format word | `0xffc36c20` | - | vertex X, Y, W (1.0 in ortho), ARGB, U, V; U/V in normalised texture coordinates (s, t), not texels |
| 0x2d00 | `0x00208c80` | bits 15-8 by internal format: RGBA/RGBA4 `0x8c`, RGB5_A1 `0x88`, RGB `0x84`, ALPHA `0x40`, LUMINANCE `0x20`, LUMINANCE_ALPHA `0x28`, INTENSITY `0x30`; bit 21 set for MODULATE with an alpha format, bit 28 instead for RGB/LUMINANCE and for DECAL/REPLACE; bits 7-0 `0x80` in a 16-bit mode, `0x09` in the harness's 32-bit mode | texel format (4444, 1555, 565, A8, L8, AL88, I8) and alpha source; low byte unknown |
| 0x2d04 | `0x00101204` | MODULATE RGBA `0x00101204`, MODULATE RGB/L `0x00101212`, MODULATE ALPHA `0x04001114`, DECAL `0x0ca82112`, REPLACE `0x04002224`, BLEND `0x04d01214` | the colour/alpha combiner of each GL environment; its bit fields are not decoded |
| 0x2d0c / 0x2d10 | `0x30000000` / `0xc0000000` | unchanged by every variant | unknown constants |
| 0x2d30 | 0 | MIN LINEAR `0x40090000`, MAG LINEAR `0x40002400`, NEAREST_MIPMAP_NEAREST `0x01000000`, LINEAR_MIPMAP_LINEAR + MAG LINEAR `0x02092400` | bit 30 filtering without mipmaps, bits 19/16 minify bilinear, 13/10 magnify bilinear, bits 25/24 mip interpolation |
| 0x2d50 | `0x0009a000` | - | level 0 base (bytes); 0x2d54..0x2d7c stayed 0 with 5 levels requested (level bases not seen) |
| 0x2d80 | `0x00200000` | 32 wide `0x00400000`, 8-bit formats `0x00100000`, 1x1 `0x00020000`, 256 wide `0x02000000` | row pitch in bytes << 16 |
| 0x2d98 / 0x2db0 | `0x40100000` | 32 wide `0x50200000`; 64 high (0x2db0) `0x60400000`; 1x1 `0x00010000`; 256x8 `0x81000000` / `0x30080000` | log2(size) << 28 \| size << 16, width / height |
| 0x2dc8 | `0x404000ff` | log2 w in 31-28, log2 h in 23-20; low byte `0xff` | sizes again (sampler) |
| 0x2dd4 | `0x01000100` | 32 wide `0x00800100`, 64 high `0x01000040`, 256x8 `0x00100200`, 1x1 `0x04000004` | 4096 / size for sizes from 2 up; 1x1 does not fit that reading |

Wrap modes: GL_CLAMP and GL_CLAMP_TO_EDGE change no register (a wrap field was not found), so a clamped texture
cannot be expressed from this evidence. Not admitted because the combiner (0x2d04) bits, the wrap field, the level
bases and the 0x2d00 low byte are not decoded, and the XP has no texture residency in CiukiOS yet; Mesa's software
path keeps drawing textured XP primitives.

### Depth formats (decision needed)

Decided by the lead in round 5 and implemented there; see "Round 5 admissions" for the new evidence.

For a 24-bit depth format both ICDs send 1 - z with unchanged compare codes: Blade 32-bit slot vertices
`(1 - z) x 0xffffff / 2` (`ztri:-1:-1:-1` -> 0, `ztri:1:1:1` -> `0x4affffff`), its RE Z likewise, its clear
`(1 - z) x 0xffffff | 0x80000000`; XP packed Z24 (0x2c28 pitch 3 x width, bit 17 clear) vertices 1 - z, clear the same.
The XP ICD clears a 32-bit Z (bit 17) to z x 0xffffffff. CiukiOS's Mesa visual is a 24-bit Z (z x 0xffffff), which the
chip models follow; the hardware clear is used for 16-bit Z only until the lead decides.

### Command order (finding)

VT8601A p.126: writing 0x2144 locks in the drawing environment registers. Every vendor record writes the command last,
just before the attribute and type; the round-1 to round-3 CiukiOS record wrote it before the Z, alpha and texture
blocks. Round 4 writes it after them, and the kernel verifier accepts only that order.

### Kernel verifiers (round 4)

- Blade (`trident_verify.c`): state blocks in fixed order, each agreeing with the command; RE records with the edge
  fields checked against each other (constants even and of the right sign, error term = dmaj - 2 dmin, end = start
  +- dmaj, start and both ends within the window plus 16 pixels for wide-line offsets), the clip bit required,
  gradients unrestricted but the minor-axis ones zero, Z thresholds pinned; strip continuations bounded to 256
  vertices and ending with a last record; the fill on an owned colour, back or Z surface with its rectangle inside the
  operation's clip (the fill does not clip).
- XP (`trident_xp_verify.c`): enable bits 11/12 with the 0x2c8c block and only on lines / triangles, draw bit 20 only
  with the line stipple, the table record (table 3, 32 entries), continuation words after a triangle (at most 256
  vertices), and the 2D fill on an owned surface below 4 MiB with the rectangle inside the binding's clip.

## Round 5 admissions (fx-tridentxp round 5, 2026-11-29)

Harness changes: the DirectDraw shim builds the attached surface chain of a complex mipmap texture (`DDSCAPS_MIPMAP |
DDSCAPS_COMPLEX`, `DDSD_MIPMAPCOUNT`, `GetAttachedSurface`), and the final surface notes carry the first 64 texel bytes of
every texture level (`texels` notes). New scenes in `test_trident_vendor.py`: `TEX_R5` (every environment x internal
format, sizes 1x1..256x8, the twelve filter pairs with a full chain, a 32x8 chain, textured perspective) and `DEPTH_R5`
(`-z=24`, `-z=32`, `-bpp=32` clears and Z triangles on both ICDs).

### Depth formats (lead decision 1)

| Engine, request | Registers | Vertex Z | glClear of depth 0.5 | CiukiOS |
| --- | --- | --- | --- | --- |
| Blade, 16-bit | 0x21d8 bits 31-30 = 00 | z x 0xffff00 | `0x7fff7fff` | as before |
| Blade, 24-bit (`-z=24`) | 0x21d8 bits 31-30 = 01 | (1 - z) x 0xffffff / 2; RE Z the same in 25.7 | `0x807fffff` = (1 - z) x 0xffffff \| 0x80000000 | **adopted**: builders (`blade_zunit`), fill value, spans store 0xffffff - d in bits 23-0 |
| Blade, 32-bit (`-z=32`) | the same 0x21d8 | z x 2^23 | `0x3fffffc0` = z x 0x7fffff80 | not used |
| XP, 16-bit | 0x2c28 bit 17 clear, pitch 2w | z | `0x7fff7fff`, 16-bit fill | as before |
| XP, 32-bit (`-z=32`) | 0x2c28 bit 17 set, pitch 4w | z | `0x7fffffff` = z x 0xffffffff, 32-bit fill | **adopted** for the 32 bpp visual's 24-bit depth: fill value, spans store d x 0xffffffff / 0xffffff |
| XP, 24-bit (`-z=24`, also in a 32 bpp mode) | 0x2c28 bit 17 clear, pitch **3w** | 1 - z | `0x807fffff` through the **16-bit** fill over w pixels | **not admitted** (below) |

Findings that bear on decision 1:
- The XP "packed 24-bit Z" is not a storage format the registers select: its state is the 16-bit Z unit's with a pitch
  of 3 x width, and its clear writes a 24-bit value with the 16-bit fill over 2 x width bytes of each 3 x width row.
  No consistent reading exists, so CiukiOS does not admit it (the round-4 report described it as packed; it is not).
- The Blade's `-z=24` and `-z=32` formats program identical registers (0x21d8 = `0x40813000`) but send different vertex
  encodings and clears; at most one of them can match the silicon. VIA VT8601A rev. 1.82 p.133 defines depth 01 as
  "24 bits (32 bits are allocated in the frame buffer with the MSB not used)", which matches the `-z=24` clear (Z in
  bits 23-0, bit 31 in the unused byte) and not the `-z=32` clear; its compare text ("written to memory if the current
  Z value is less than the Z value in memory", 0x214c) is stated for every depth, so the `-z=24` path with unchanged
  codes reverses the depth test unless the 24-bit pixel engine compares inverted values. The chip model adopts the
  vendor reading (stores 2 x the vertex value, compares 0xffffff - v) as an exact-chip item.

### XP 2D range (lead decision 2)

Fills at any 16-byte aligned base below the card's 16 MiB (`GPUHIST_TRIDENT_XP_FILL_LIMIT`, verifier `XP_FILL_LIMIT`): the
pitch field (bytes, a multiple of 16) starts at bit 22, above a 22-bit base / 16 field. X.Org `xp_xaa.c`
`XPInitializeAccelerator` writes 0x2150 = displayWidth << (18, 19, 20 by depth), i.e. the pitch in bytes << 18 with base 0.
The 3D registers 0x2c50/0x2c24 keep bases below 8 MiB.

### XP texture unit (admitted)

Every captured record (`TEX_R5`) is reproduced word for word by `gpuhist_trident_xp_texture_block`; register order of
the ICD:

| Block | Registers (in order) and values |
| --- | --- |
| 1 | 0x2d00 = format word \| `0x09`; 0x2d94 = `0x20002000`; 0x2d04 = combiner; 0x2d08 = 0; 0x2d0c = `0x30000000`; 0x2d10 = `0xc0000000`; 0x2d28 = 0x2d2c = 0; 0x2d30 = filter; 0x2d38 = 0; 0x2d50 + 4l = level l base (12 registers, 0 beyond the levels); six triplets (0x2d80 + 4k pitch, 0x2d98 + 4k width, 0x2db0 + 4k height), level 2k in bits 31-16 and 2k + 1 in bits 15-0; 0x2dc8 = sizes; 0x2dd4 = reciprocals |
| 2 | 0x2d00 = format word \| `0x80`; 0x2d04; 0x2d0c; 0x2d10; 0x2d14 = 0; 0x2d28 = 0; 0x2d34 = 0; 0x2d38 = 0; 0x2dc8; 0x2dd8 = 0 |

| Field | Encoding | Evidence |
| --- | --- | --- |
| Format word (0x2d00 bits 31-8) | format byte (bits 15-8): ARGB4444 `0x8c`, RGB565 `0x84`, ARGB1555 `0x88`, A8 `0x40`, L8 `0x20`, A8L8 `0x28`, I8 `0x30`; bit 21 for MODULATE with a format that has alpha, bit 28 otherwise | env x format matrix |
| Combiner (0x2d04) | MODULATE: `0x00101204` (alpha formats), `0x00101212` (565, L8), `0x04001114` (A8); DECAL: `0x0ca82112` (4444, 1555), `0x04002212` (565); REPLACE: `0x04002224` (alpha formats), `0x04002212` (565, L8), `0x04001112` (A8); BLEND `0x04d01214` / `0x04d01212`; DECAL on A/L/LA/I: texturing disabled (0x2c04 bits 8/10 clear, format word 0) | env x format matrix |
| Filter (0x2d30) | minify linear `0x90000`, magnify linear `0x2400`, mip nearest bit 24, mip linear bit 25, bits 31-28 = max(log2 w, log2 h) when the minify and magnify filters differ (a mip filter always differs) | 12 filter pairs; 16x16: 4, 32x8 and 32x32: 5, 64x64: 6, 256x256: 8 |
| Levels | base per level (0x2d50..0x2d7c); pitch = width x bytes per texel; size field log2 << 12 \| size | 5-level 16x16 and 6-level 32x8 chains |
| 0x2dc8 | log2 w << 28 \| log2 h << 20 \| `0xff` | sizes |
| 0x2dd4 | 4096 / max(w, 4) in 31-16; 4096 / h for h >= 8, else 4, in 15-0 | 1x1, 2x2, 4x4, 8x2, 16x16, 16x64, 128x64, 256x8 |
| Texels | row-major, width x bytes per texel per row even where the surface pitch is larger (2x2, 1x4, 2x4), the ICD's truncation | `texels` notes |
| Vertex | format bits W `0x4000` and U/V `0x0c00`; X Y [Z] W ARGB [fog] U V; W = 1 / clip w (C:persp: 0.5, 0.25, 0.125); U/V = s, t unscaled | `tex:`, `persp` |
| Wrap | no field: GL_CLAMP and GL_CLAMP_TO_EDGE change no register (superseded by "Round 6 admissions": GL_CLAMP sets 0x2d00 bits 1/4) | round 4 |

CiukiOS admits MODULATE (seven formats), DECAL (565, 4444, 1555) and REPLACE (all but A8, whose vendor word keeps
the fragment alpha where OpenGL 1.1 table 3.18 takes the texel's), GL_REPEAT only, power-of-two sides up to 256, the
full chain for a mipmap filter; texture blocks travel in every textured record (round 6, lead decision 3: once per state
and submission) (stateless records, like the rest of the
XP grammar). The kernel verifier (`trident_xp_verify.c xp_texture_block`) checks the register order, the vendor
(format word, combiner) pair, the constants, the filter field against the sizes, 0x2dd4 against 0x2dc8, and every
level's size fields, pitch and extent inside the owner's texture surface (pinned by owner and generation).

### Strips through the render stage

The render-stage hook (`trident_probe.c gpuhist_trident_render_strip`, PATCHES.md "Round 17e") sends Mesa's
GL_TRIANGLE_STRIP and GL_TRIANGLE_FAN as runs of up to 32 vertices in one strip record on both engines (round-4
grammar); flat shading, polygon stipple and textured Blade strips keep the per-triangle records (round 6: textured Blade
strips and the element table too).

## Round 6 admissions (fx-tridentxp round 6, 2026-11-29)

Harness changes (`tests/host/trident_vendor/capture.c`): scenes `tline:x0:y0:s0:t0:w0:x1:y1:s1:t1:w1[:argb0:argb1]` and
`tpoint:x:y:s:t:w[:argb]` (textured lines and points; each vertex is `glVertex4f(x w, y w, 0, w)` after
`glTexCoord2f(s, t)`, so 1/w varies along the primitive), `texenvcolor:r:g:b:a` (GL_TEXTURE_ENV_COLOR), `wrap:s:t`,
`texenv:mode` and `texquad:n` (n textured triangles of one state). New capture sets in `test_trident_vendor.py`:
`SCENES_R6_BLADE` (13 textured line/point scenes, 20 wide-point scenes `ps:N,point:x:y`) and `SCENES_R6_XP`
(`texquad:3`, BLEND x 7 formats x 16/32 bpp, GL_CLAMP x filters, MODULATE with an environment colour).

### XP placement (lead decision 4)

`C:triangle` and `texquad:`: the XP ICD sends a triangle vertex at GL window x - 0.5 and height - y - 0.5 - 2^-11
(GL (8, 8) in a 64-row window: x `0x40f00000` = 7.5, y `0x425dff80` = 55.5 - 2^-11; x carries no bias). The glue sends
upstream's window position less (SUBPIXEL_X + 0.5, SUBPIXEL_Y + 0.5 + 2^-11) for XP triangles, strips and fans
(`trident_probe.c`); builder and verifier admit triangle coordinates down to -0.5 - 2^-11 (`0xbf002000`), lines and
points stay at >= 0 (their truncated placement is round 4's). The chip model samples pixel (x, y) at integer positions,
so GL's pixel-centre coverage is unchanged (exact-chip item 18).

### XP texture load once per state (lead decision 3)

`texquad:3`: one load (both blocks) and three triangles without blocks; `C:texture`: a filter/environment change reloads
block 1 before the next draw (the ICD's second block is not re-sent there). CiukiOS sends both blocks once per texture
state and submission: the textured record keeps its fixed order (state registers, [blocks], format, draw, vertices)
and omits the blocks when `gpuhist_trident_xp_state.texture_resident` is set; the glue sets it when the blocks of the
current state were already sent in the same submission (`xp_texture_mark`/`xp_texture_sent`, compared word for word,
reset by every flush). The kernel verifier (`trident_xp_verify.c xp_record_words`) admits a textured record without
blocks only after a verified texture load earlier in the same stream (per-stream state, as the stipple table);
`gpuhist_trident_xp_record_words` alone (one record) still requires the blocks.

### XP BLEND and the environment colour

`texenvcolor:` x `tex:`: the environment colour goes into 0x2d08 in every environment and also into 0x2d2c with
GL_BLEND, encoded for the screen depth: 16 bpp A8 R5 G6 B5 in bytes 3..0, 32 bpp A8R8G8B8, each channel
round(c x max) ((0.1, 0.9, 0.33, 0.6) -> `0x9903390a` / `0x991ae654`). BLEND combiner words: `0x04d01214` (4444, 1555,
format word bit 21) and `0x04d01212` (565, A8, L8, A8L8, I8, bit 28). Admitted: RGBA (4444, 1555), RGB (565) and
LUMINANCE (L8); the A8, A8L8 and I8 words keep the fragment alpha (selector 0x12) where OpenGL 1.1 table 3.18 takes
A_f A_t or the intensity blend, so Mesa draws those (superseded by "Round 7 admissions": ALPHA as MODULATE, A8L8/I8
with the vendor's words where the alpha is unobservable). The chip model reads bits 23-16 = 0xd0 as the GL BLEND colour
C_f (1 - C_t) + C_c C_t with C_c from 0x2d2c (exact-chip item 19).

### XP GL_CLAMP

Correction of round 4/5 ("the vendor programs no wrap field"): those captures always passed GL_REPEAT. With GL_CLAMP
the ICD sets 0x2d00 bit 1 (s) and bit 4 (t) of block 1's low byte (`0x09` -> `0x0b`, `0x19`, `0x1b`) and, when the
minification filter is linear within a level (GL_LINEAR, LINEAR_MIPMAP_*), 0x2d10 bit 15 (s) / bit 14 (t) in both
blocks (`0xc0008000`, `0xc0004000`, `0xc000c000`); the magnification filter does not matter. GL_CLAMP_TO_EDGE and
GL_MIRRORED_REPEAT change no register, so Mesa draws them (round 7: the XP ICD reports OpenGL 1.2.1 but refuses both with
GL_INVALID_ENUM, "Round 7 admissions"). Builder, verifier and glue
admit GL_CLAMP; the chip model clamps to the edge texels (whether the engine blends a border under linear filtering
is exact-chip item 20).

### Blade textured RE lines and points (VT8601A p.122)

`tline:` and `tpoint:` on `tridicdp.dll`: attribute `0x70000009` (texture, perspective and colour parameters, sub-pixel,
Bresenham; `0x70000029` flat/points; bit 31 with Z), command bit 24, the triangle records' texture block (0x21a0,
0x21a4, 0x21ac, 0x2150, level bases). RE data: edge (3), texture (6: U0, V0, dU/dx, dU/dy, dV/dx, dV/dy in 16.16),
perspective (3: W0, dW/dx, dW/dy in 4.28), colour (9, or 1 flat), Z (5). The vendor's normalisation, from the
captures:

| Case | W | U, V |
| --- | --- | --- |
| line | 0.5 q / max(q0, q1), q = 1 / clip w (`tline:..:1:..:0.25` -> W 0.125 .. 0.5) | u W, v W with u = s x width, v = t x height |
| point | q (`tpoint:..:0.5` -> W 2.0) | u W, v W |

Gradients are per major step on the Y slot (X slot 0), truncated toward zero; a wide line repeats the texture words
in each record. `gpuhist_trident_i1_prim_packet` reproduces the edge and the 9 texture words of all 13 captured
records word for word (`test_round6_blade_match_vendor`); the verifier requires the texture block, command bit 24,
attribute bits 30-29, no X gradients, no gradient on a point, and W > 0 at both ends. The chip model samples
(U / W, V / W) per walked pixel with the triangles' texture unit.

### Blade wide points

`ps:2..8` with `point:` at integer, half and near-half positions: a point of size n > 1 is n records, one per column
from the top-left pixel of OpenGL 1.1's square (section 3.3: odd sizes around the pixel centre, even sizes around the
nearest pixel corner), each with DW0 = top << 20 | x << 4, DW1 = 0, DW2 = `0x00010000` (error term 1) and end
coordinate top + n + 1; size 1 keeps end = top + 1 and DW2 = 0. The columns and top row match GL exactly; walked
literally under the round-4 end rule the record covers n + 1 rows, one more than GL (exact-chip item 21; CiukiOS sends
the vendor's records, `gpuhist_trident_blade_point_origin` gives the origin). A textured wide point repeats the
point's texture words in every column.

### Blade -z=32 path (lead decision 2)

Each pixel format uses the vendor's own path: the 24-bit visual (what CiukiOS exposes at 32 bpp) the `-z=24` path
((1 - z) x 0xffffff / 2, clear (1 - z) x 0xffffff | 0x80000000), a 32-bit visual the `-z=32` path, now in the builder
(`target.depth_bits = 32`): vertex z x 0xffffff / 2, RE Z its 25.7 (`zline:` -z=32: 1.0 -> `0x3fffffc0`), clear
z x 0x7fffff80. Both program 0x21d8 = `0x40813000`; at most one can match the silicon's compare rule, the chip model
offers both readings (`z32`), exact-chip item 22. CiukiOS's Blade layout reports 16- and 24-bit depth only
(`trident_3d_drm.c`), so no visual reaches the 32-bit path today.

### Strips: textured Blade strips and the element table

The render-stage hook now also takes textured Blade strips (the TEX0 vertex, the texture resident in the owner's heap;
Blade fog stays untextured) and the element table: `gpuhist_trident_hook_strips(trident_render_tab_verts,
trident_render_tab_elts)` (build-time edit, PATCHES.md "Round 17f"), so glDrawElements strips and fans reach both
engines as strip records.

## Round 7 admissions (fx-tridentxp round 7, 2026-11-29)

Harness changes (`tests/host/trident_vendor/capture.c`): scenes `strings` (GL_VENDOR/RENDERER/VERSION/EXTENSIONS),
`geterror`, `gettexparam:pname` and `lightmodel:pname:value`. New capture sets in `test_trident_vendor.py`: `SCENES_R7`
(both ICDs) and `SCENES_R7_XP` (textured lines and points with Z, fog, perspective W, stipple and width; 20 wide-point
scenes `ps:N,point:x:y` and a textured wide point; wide lines `lw:2..6` in both majors).

### What the ICDs offer (lead decisions: "where the vendor drives them")

| Feature | Evidence (`SCENES_R7`) | Consequence |
| --- | --- | --- |
| Versions | Blade ICD `1.1.0` "Blade 3D", XP ICD `1.2.1` "Blade XP/AGP"; extensions `GL_EXT_abgr GL_EXT_bgra GL_EXT_compiled_vertex_array GL_EXT_packed_pixels GL_EXT_paletted_texture GL_EXT_vertex_array GL_WIN_swap_hint` (the XP ICD also `GL_ARB_multitexture`) | no edge-clamp, mirrored-repeat or separate-specular extension |
| GL_CLAMP_TO_EDGE (0x812F), GL_MIRRORED_REPEAT (0x8370) | both ICDs: `glGetError` = GL_INVALID_ENUM after `glTexParameteri`, `GL_TEXTURE_WRAP_S` still GL_REPEAT | never programmed by the vendor (the XP ICD reports OpenGL 1.2.1 yet refuses GL 1.2's GL_CLAMP_TO_EDGE): Mesa draws them |
| GL_SEPARATE_SPECULAR_COLOR (GL_LIGHT_MODEL_COLOR_CONTROL 0x81F8 = 0x81FA) | both ICDs: GL_INVALID_ENUM; the lit colour stays in the primary colour (round 4) | Mesa draws it (`_TriangleCaps` DD_SEPARATE_SPECULAR keeps the software path) |
| 32-bit Z on the Blade (lead decision 1) | the Blade ICD exports no `DrvDescribePixelFormat`; its pixel formats are the Windows 2000 display driver's (`trid3d.dll` `DrvDescribePixelFormat`, DRVFN index 0x37 at RVA 0x41e40): 16 bpp table at VA 0x57658, 32 bpp at 0x576f8, four formats each (single/double buffered, Z 0 or 16, stencil 8, accumulation 64) | the vendor exposes no 24- or 32-bit Z Blade visual: no 32-bit Z visual in CiukiOS (the `-z=32` builder path stays unused) |

### XP textured lines and points

`tline:`, `tpoint:` on `tridicdf.dll`: the textured triangle's vertex layout X Y [Z] W ARGB [fog] U V (format `0xffc36c10`
for a line, `0xffc36c00` for a point; Z adds 0x8000), W = 1 / clip w (C:persp), U/V = s, t unscaled, the positions as the
untextured line and point (x and height - 1 - y of the truncated window position: `tline:4.5:4.25:..:60.75:40.5` ->
(4, 59), (60, 23)). A stippled textured line (`enable:0x0B24` with `tline:`) sets 0x2c04 bits 11, 8 and 10 and the draw
word's restart bit 20; a wide textured line is the untextured wide line's records with the texture words. The texture
blocks are the triangles' (once per state and submission). Builder `gpuhist_trident_xp_tex_prim_words`; the kernel
verifier admits texture on lines (stippled too) and points; the chip model samples a line's s, t perspective-correct per
stepped pixel and a point with the magnification filter (exact-chip item 23).

### XP wide points

`ps:N,point:` (N = 2, 3, 4, 5, 8 at integer, half and near-half positions) and `ps:3,tpoint:`: the ICD writes the state
once and then N x N one-pixel points, each its own format word, draw word `0xffe08081` and vertex, rows top to bottom
(vendor y ascending) and each row left to right, from the top-left pixel of OpenGL 1.1's square (section 3.3; the
rule `gpuhist_trident_blade_point_origin` already computes for the Blade): `ps:3` at (20, 30) -> x 19..21, vendor y 32..34;
`ps:2` at (20, 30) -> x 19, 20, y 33, 34; every point carries the same Z, colour, fog and W/U/V. Builder
`gpuhist_trident_xp_point_grid_words` (sizes 1..8); the verifier admits up to 64 points after the record's state, each with
the record's own format word.

### XP wide lines (correction of round 4)

`lw:1..6` x four directions on both ICDs: the XP ICD's minor offsets, in its own coordinates, run from -(w >> 1) on an
x-major line (along height - 1 - y: w = 2 rows 58, 59 for a line at vendor row 59) and from -((w + 1) >> 1) on a y-major
line (along x: w = 3 columns 2..4 for a line at x 4); the Blade ICD's from -((w - 1) >> 1) on both (round 4). Round 4's
glue used the Blade rule for the XP, one row or column off for even widths (x-major) and odd widths (y-major); the glue
now follows each ICD.

### XP BLEND on ALPHA, LUMINANCE_ALPHA and INTENSITY

The vendor's words for these formats are `0x04d01212` with 0x2d00 bit 28 (round 6). OpenGL 1.1 table 3.18 gives BLEND on
ALPHA as C = Cf, A = Af At, which is MODULATE on ALPHA: CiukiOS sends the vendor's own MODULATE A8 record (`0x00204000`,
`0x04001114`) and the builder refuses the vendor's A8 BLEND word (its colour would read an A8 texel's colour). On
LUMINANCE_ALPHA and INTENSITY the vendor's words give GL's colour and keep the fragment alpha where the table takes Af At
or the intensity blend; the builder and verifier admit them, and the glue sends them only where nothing reads the alpha
result (no alpha test, no SRC_ALPHA/ONE_MINUS_SRC_ALPHA/SRC_ALPHA_SATURATE factor, a drawable without alpha bits), so the
image equals GL's; Mesa draws the other cases (exact-chip item 26).

## Round 8 admissions (fx-tridentxp round 8, 2026-11-29)

Lead decision 2: the XP ICD's second texture unit (`GL_ARB_multitexture`), decoded from the vendor's own records.
Harness changes (`tests/host/trident_vendor/capture.c`): the ARB entry points through the ICD's `DrvGetProcAddress`
(opengl32's `wglGetProcAddress` path); scenes `mexts` (GL_MAX_TEXTURE_UNITS_ARB), `texdef:unit:ifmt:WxH:min:mag:wraps:
wrapt:env:levels` (a texture on a unit, its texels encoding unit, level and index), `active:N`, `mtri[:n]`
(multitextured triangles, different coordinates per unit, W 1 / 0.5 / 0.25) and `mprim:K` (strip, fan, line, point).
Capture sets in `test_trident_vendor.py`: `SCENES_R8_XP` (unit 1 against every format x environment, the filter and
wrap matrix, seven sizes, unit 0's formats beside it, the environment colours, fog, Z, 32 bpp, strips, fans, lines,
stippled and wide lines, points and the wide-point grid, a state change, unit 1 alone, unit 1 disabled) and
`SCENES_R8_SLOTS` (every pair of square mipmap chains 1..256, 81 pairs, and the non-mipmap "full" layouts).

### What the ICD offers

`mexts` on `tridicdf.dll`: GL_MAX_TEXTURE_UNITS_ARB = 2, `glActiveTextureARB`, `glMultiTexCoord2fARB` and the other ARB
entry points resolve. The Blade ICD (`tridicdp.dll`) lists no `GL_ARB_multitexture` (round 7 `strings`). Upstream
Mesa 6.5.3's trident driver enables no extension (`tridentDDInitExtensions` is empty) and sets
`Const.MaxTextureUnits = 1` ("Permedia 3"); the CiukiOS glue (`gpuhist_trident_span_init`) enables
`ARB_multitexture` with two units on the XP engine only.

### The two-unit record

One texture load sets up both units: the same two blocks of 52 register writes (round 5), in the same order, with
unit 1's fields filled in. Per primitive: 0x2c04 bit 9 (unit 1 enable, beside bits 8 and 10), format word bits 9-8
(`0x0300`: a second U/V pair after the first), draw word bit 4 (`0xffe08091`, lines `0xffe88091`, stippled restart
`0xfff88091`, strip continuations `0x7091`/`0x3891`). Vertex: X Y [Z] W ARGB [fog] U V U1 V1 (s, t unscaled, as unit 0).

| Register | Unit 1's field (unit 0's unchanged) |
| --- | --- |
| 0x2d0c (both blocks) | low byte = unit 1's format byte (unit 0's table: 4444, 565, 1555, A8, L8, A8L8, I8) |
| 0x2d10 (both blocks) | bit 19 where unit 0 would set the format word's bit 21 (MODULATE on a format with alpha; BLEND on 4444/1555), else bit 26 |
| 0x2d14 (block 2) | unit 1's combiner word (table below) |
| 0x2d30 bits 31-28 | the last slot unit 0's sampler may reach (slot sharing below) |
| 0x2d34 (block 2) | last slot << 28, unit 1's filter bits (unit 0's encoding: 0x90000, 0x2400, bit 24, bit 25), slot offset << 5 without a mip filter |
| 0x2d38 (both blocks) | slot offset << 24, unit 1's GL_CLAMP edge bits 15 (s) / 14 (t) under linear minification |
| 0x2d00 (block 2) | low byte 0x80 \| unit 1's wrap: 0x09, bit 1 clamps s, bit 4 clamps t (`0x8b`, `0x99`) |
| 0x2d50.. level slots | unit 0's levels from slot 0, unit 1's from the slot offset |
| 0x2d98.. / 0x2db0.. | pitch and size fields per slot, as round 5, of whichever unit holds the slot |
| 0x2dc8 (both blocks) | unit 1's log2 width in bits 27-24, log2 height in 19-16 |
| 0x2dd8 (block 2) | 4096 / max(width, 4) << 16 \| 4096 / max(height, 4) (`8x2`: `0x02000400`; `1x1`: `0x04000400`; unlike 0x2dd4, whose low half is 4 below height 8) |

Unit 1's combiner words (0x2d14); the selector byte maps unit 0's 0x12/0x11/0x22/0x21 to 0x82/0x84/0x42/0x44, the
alpha and operation bytes are unit 0's:

| Environment | 4444, 1555 | 565 | A8 | L8 | A8L8, I8 |
| --- | --- | --- | --- | --- | --- |
| MODULATE | `0x00108214` | `0x00108212` | `0x04008414` | `0x00108212` | `0x00108214` |
| DECAL | `0x0ca84412` | `0x04004212` | unit disabled | unit disabled | unit disabled |
| REPLACE | `0x04004224` | `0x04004212` | `0x04008412` (not sent) | `0x04004212` | `0x04004224` |
| BLEND | `0x04d08214` | `0x04d08212` | (not sent) | `0x04d08212` | `0x04d08212` (round 7's restriction) |

Not sent, as round 7 decided for unit 0: REPLACE on A8 (the vendor's word keeps the previous stage's alpha where GL
takes the texel's) and BLEND on A8 (its colour would read an A8 texel's colour; GL's BLEND on ALPHA is MODULATE, which
the glue sends). DECAL on ALPHA/LUMINANCE/LUMINANCE_ALPHA/INTENSITY is undefined in OpenGL 1.1 and the ICD disables the
unit: CiukiOS lets Mesa draw it.

### Environment colour

The ICD never programs unit 1's own GL_TEXTURE_ENV_COLOR: 0x2d2c carries unit 0's colour when either unit uses BLEND
(`texenvcolor:` per unit). The glue sends unit 1 BLEND only when both units' colours are equal; otherwise Mesa draws.
The colour encoding is the binary32 product c x max rounded to nearest with ties to even (`texenvcolor:0.3` at 32 bpp:
76.5 -> `0x4c`); round 6's glue rounded ties up (correction, both units).

### Level-slot sharing

The two units share the twelve level slots. With either unit mipmapped, or with different minification and
magnification filters ("full"), unit 0 reserves slots 0..a and unit 1 slots a+1..a+1+b, a and b the largest log2 side
of each texture. When a + b > 10 both shrink: e = a + b - 9, each loses e / 2, and for odd e the larger loses one more
(neither when equal): 256 + 16 -> (6, 3), 64 + 64 -> (5, 5), 256 + 256 -> (5, 5). The smallest levels beyond a shrunk
chain are not placed, as the vendor drops them. Otherwise unit 0 takes slot 0 and unit 1 slot 1.
`gpuhist_trident_xp_unit_slots` (builder) and the verifier's own copy reproduce all 81 pairs and the full layouts.

### Filter quirk

Of the 144 filter pairs captured, when unit 1 minifies GL_NEAREST without a mip filter and magnifies GL_LINEAR the ICD
also sets the minify-linear bits 0x90000 in both units' filter words. The builder copies it (vendor words); the glue
leaves that pair to Mesa (`gpuhist_trident_xp_filter_quirk`), because the chip would then minify both units linearly
where GL asks for nearest (exact-chip item 28).

### Unit 1 alone

With unit 0 disabled and unit 1 enabled the ICD programs unit 1 as the first stage, with its own texture and
coordinates and one U/V pair. Upstream's vertex emitter places unit 1's coordinates in the TEX1 slot only, so CiukiOS
draws that case with Mesa; units 2-7 do not exist on the XP.

### Admission

Builder (`trident_xp.c`): `gpuhist_trident_xp_texture_blocks`, records, strips, fans, lines (stippled, wide), points
and the point grid with two units. Kernel verifier (`trident_xp_verify.c`): the enables must name exactly the units
the stream's verified load set up; unit 1's combiner, format byte, alpha bit, filter, wrap, slot layout, level sizes
and bases (inside the owner's texture heap) are checked; the draw word's bit 4 must match the format's second pair.
Chip model: two GL stages (unit 0 then unit 1, table 3.18 each). Glue (`trident_span.c`, `trident_probe.c`): both
textures resident at once in the owner's heap (if placing unit 1 empties the heap, unit 0 is placed again; if both do
not fit, Mesa draws), upstream's TEX1 vertex (`tmu_source[1] = 1`).

## Round 9 admissions (fx-tridentxp round 9, 2026-11-29)

Lead decisions 2 and 3 (driver rule 2: send the vendor's words).

### Unit 1's GL_NEAREST-minify / GL_LINEAR-magnify pair

Sent as the ICD sends it (round 8 left it to Mesa): the builder's `gpuhist_trident_xp_texture_blocks` already sets the
minify-linear bits 0x90000 in both units' filter words for that pair, and the round-8 comparison
(`test_round8_xp_multitexture_match_vendor`, the `('0x2600', '0x2601', 1)` scene) checks it word for word. The glue no
longer refuses it (`trident_span.c xp_texture_state`). The engine's behaviour stays exact-chip item 28.

### Unit 1 alone

New captures on `tridicdf.dll` (`SCENES_R9_XP` in `tests/host/test_trident_vendor.py`): unit 0 defined and disabled,
unit 1 enabled with BLEND and a GL_TEXTURE_ENV_COLOR per unit that differs (`texenvcolor:` before and after the
unit-1 `texdef:`; 16 and 32 bpp; RGB and LUMINANCE), unit 1 with LUMINANCE MODULATE, RGBA REPLACE, RGBA DECAL,
INTENSITY, a 5-level linear mipmap chain, GL_CLAMP with linear minification, nearest-minify/linear-magnify, Z, fog, and
the strip, fan, line and point primitives. Result:

| Item | What the XP ICD does |
| --- | --- |
| Stage | Unit 1 is the first stage: unit 0's 52-write load, 0x2c04 bits 10-8 = `0x5` (bit 9 clear), format bits 9-8 clear, draw word bit 4 clear |
| Texture | Unit 1's texture in unit 0's fields (format byte, combiner 0x2d04, filter, wrap, sizes, reciprocals, level slots from 0) |
| Coordinates | Unit 1's s, t as the record's only U/V pair (`mtri` gives the units different coordinates) |
| Environment colour | **Unit 1's own** colour in 0x2d08 and 0x2d2c (three scenes with differing colours; unit 0's is not used) |

The CiukiOS builder fed unit 1's state as stage 0 reproduces all 17 loads and 15 records (triangles, strip, fan, lines,
points; Z, fog) word for word (`test_round9_unit1_alone_match_vendor`; DECAL on INTENSITY is refused as for unit 0).

Upstream Mesa 6.5.3's `tridentChooseVertexState` (trident_vb.c) emits texture coordinates only when unit 0 is on.
CiukiOS follows Mesa 6.5.3's own mga driver, the same-era driver with the same vertex template
(`mgavb.c mgaChooseVertexState`: the TEX0 slot when unit 1 alone is on; `mga_texstate.c mgaUpdateTextureState`:
`tmu_source[0] = 1`, "If only OpenGL TEXTURE1 is enabled, then the hardware TEXTURE0 must be used"; MesaLib-6.5.3.tar.gz
SHA-256 `4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf`): the build copy's
`tridentChooseVertexState` sets the TEX0 bit and `tmu_source[0] = 1` for unit 1 alone (PATCHES.md "Round 17i"). The
glue's `gpuhist_trident_xp_scene_state` then programs unit 1 as stage 0 with its own colour, and the residency places
unit 1's texture.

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
10. XP lines/points (round 3): the end-pixel rule and the interpolation along a line. Round 4: both ICDs truncate a
    non-integer window position (point:, line: captures).
11. XP fog (round 3): the engine is taken to blend RGB toward 0x2c0c by the interpolated per-vertex factor, alpha kept;
    what 0x2c10/0x2c14 do when the vertex carries a factor is unknown (CiukiOS writes them as the vendor does). Blade
    fog is the vendor's CPU blend of the vertex colours (exact only at the vertices).
12. Blade lines and points (round 4: decoded and admitted, see "Round 4"): the end-pixel rule (the manual says the end
    coordinate is inclusive, the vendor's point record implies exclusive), the error-term tie, the style count per
    walked pixel. Blade polygon stipple draws nothing in hardware (C:stipple: no primitive emitted).
13. Round 4: XP polygon-stipple alignment for window heights that are not a multiple of 32; the XP continuation slot
    reading (0x3881 / 0x7081); the XP 2D destination field widths (CiukiOS: bases below 4 MiB); the 24-bit and XP
    32-bit Z encodings (section "Depth formats").

14. Round 5, depth: the Blade 24-bit Z as the vendor's `-z=24` path (factor 2 between vertex and stored value, compare
    on de-inverted values), against the VT8601A compare text; the Blade `-z=32` path on the same registers; the XP
    32-bit Z storage (z x 0xffffffff); the XP `-z=24` state (16-bit Z unit at a 3 x width pitch), not admitted.
15. Round 5, XP 2D fills at bases up to 16 MiB (field widths).
16. Round 5, XP texture unit: the combiner word's bit fields (the chip model's selector reading), the engine's LOD
    arithmetic, the 0x2dd4 low half below height 8, the constants 0x2d0c/0x2d10/0x2d94 and the second block.
17. Round 5, XP triangle y up to height + 1/8 (upstream's viewport); the XP rasterization convention (the vendor
    offsets triangles by -0.5 pixel, CiukiOS sends upstream's window coordinates and the chip model samples pixel
    centres).

18. Round 6, XP placement: the vendor's GL - 0.5 (y - 2^-11) positions with integer sampling in the chip model; the
    engine's sampling point and edge rule (item 17's centre sampling is superseded).
19. Round 6, XP BLEND: the combiner's bits 23-16 (0xd0) read as the GL BLEND colour and the 16 bpp environment colour
    precision (R5 G6 B5).
20. Round 6, XP GL_CLAMP: edge texels in the chip model; the meaning of 0x2d10 bits 15/14 under linear minification
    (a border blend or the edge) is unknown.
21. Round 6, Blade wide points: the vendor's records cover n + 1 rows under the round-4 end rule, one more than GL; the
    RE's sampling step for textured lines (u = U / W at walked step i).
22. Round 6, Blade -z=32 against -z=24 on the same 0x21d8: at most one compare reading is the silicon's.

23. Round 7, XP textured lines and points: the engine's sampling step along a line and its LOD for lines and points
    (the chip model: perspective-correct s, t per stepped pixel, LOD from one step; points magnified).
24. Round 7, XP wide points: the coverage of each one-pixel point command (the round-4 point rule).
25. Round 7, XP wide lines: the vendor's asymmetric offsets on y-major lines, copied as sent.
26. Round 7, XP BLEND on A8L8/I8: the fragment-alpha reading of the vendor's word (sent only where no alpha is read).

27. Round 8, XP unit 1: the combiner's second-stage selector reading (0x82/0x84/0x42/0x44 as unit 0's 0x12/0x11/0x22/0x21
    with the previous stage as the fragment), the 0x2d10 bit 19/26 meaning and the 0x2dd8 reciprocals (the chip model
    samples by the level sizes).
28. Round 8, XP filter quirk: what the engine does with both units' minify-linear bits for unit 1's GL_NEAREST /
    GL_LINEAR pair (sent by the vendor, not by CiukiOS).
29. Round 8, XP level slots: the engine's level selection inside a shrunk chain and the meaning of the last-slot fields
    0x2d30/0x2d34 bits 31-28 (the chip model selects among the levels placed in the unit's own slots: unit 0's end at
    unit 1's first slot).

30. Round 9, XP unit 1 alone: that the first stage reads nothing of unit 0's disabled state (the vendor's own
    sequence, unverified on silicon).
31. Round 9, 5:5:5 desktops: the engines render R5G6B5 into the back plane and the kernel converts the copied frame
    (pixman's rule); whether a Blade or XP renders X1R5G5B5 directly is not known from any public source.

Documents only the owner could provide: Trident's CyberBlade XP/XP4/Blade3D programming manuals; a register
trace of the vendor driver on a real 9880/8500/9910; the Windows 9x Blade display drivers (their pixel-format lists,
for a 24- or 32-bit Z Blade visual).
