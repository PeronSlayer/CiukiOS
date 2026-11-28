# SiS 315/330 3D command grammar (CiukiOS interoperability specification)

Status: derived 2026-11-28 (fx-sis315 round 2) under the owner decision of 2026-11-28 10:43 (option 1).
This document is the only place where the 3D command grammar of the SiS 315 family is written down in the
CiukiOS tree. It is a specification written by CiukiOS from observation; it contains no vendor code, no
vendor tables and no vendor strings. The renderer (`sdk/mesa-historical/sis315_emit.c`), the kernel
verifier (`src/kernel/drivers/video/sis/sis315_3d_verify.c`) and the host chip model
(`tests/host/sis315_model.c`) implement it. Legal basis, method and status are recorded in
`docs/design/gpu-historical-ports.md`, "Round 18".

## 1. Evidence

Two evidence kinds are used; every item below carries one tag.

- **[C]** capture: the command buffers that SiS's own Windows 2000/XP OpenGL ICD hands to its display
  driver, recorded by a CiukiOS interoperability harness (Section 9) while it ran small GL programs.
- **[D:address]** static disassembly of the same ICD (`llvm-objdump`/`objdump -d -M intel`), with the virtual
  address of the instruction that establishes the fact (image base 0x69000000).
- **[X:file:line]** a public open-source file in the tree (the X.Org `xf86-video-sis-0.12.0` DDX).

The analysed binaries come from the owner-supplied driver pack (ignored by git, never committed or
redistributed): `third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)/Driver/D/`.

| Folder | File | Version | SHA-256 |
| --- | --- | --- | --- |
| A0400 | `sisgl.dll` (ICD, internal name OGLDRV.dll) | 6.14.10.3652 (INF `DriverVer=01/25/2005`) | `2480ce94628389c6a484e81dd025b5f87326e5e07ef6eb7ac0a21be55b32fe15` |
| A1600 | `sisgl.dll` | 6.14.10.3611 (INF `DriverVer=08/05/2004`) | `d97dbe9486962a1a1ddbf35d80537e7e9bb262e800202f5dfc19e2985a2a99d4` |
| A0400 | `sisgr.inf` | | `ea2321eca054695fc59c97985192425fd61aed3eba397461b365dc951e5fec6a` |
| A0400 | `sisgrv.dll` (display driver) | | `a887da1d51653b79545666a64474e9076be48fa57e721a01c2aa8e5ac0186904` |
| A0400 | `sisgrp.sys` (miniport) | | `3ddebef431c47c4d4ad66d607a93f76df0434e61b2de5609414480bc72ab3b3d` |

All addresses below refer to the A0400 build unless stated. `sisgr.inf` (A0400) binds PCI 1039:0325,
1039:0330 and 1039:6325.

## 2. Chip classes

The ICD asks the display driver for a raw chip type (escape sub-command 0x0F, field 4 of the reply,
[D:0x6901283e]) and maps it with a jump table [D:0x69018ab8..0x69018bd7]:

| Raw type | ICD name | Class | Notes |
| --- | --- | --- | --- |
| 5 | SiS310 | 0x100 | no 3D function table is installed for this class [D:0x690170a9]: unsupported |
| 6 | SiS315 | 0x200 | same: unsupported by this ICD build |
| 7 | SiS325 | 0x400 | 315PRO/325 (PCI 0325) |
| 9, 10, 11, 12, 18, 20 | 640, 740, 650, 651/M650, 661, 741 | 0x400 | integrated 650-family (PCI 6325) |
| 16 | SiS330 | 0x800 | Xabre (PCI 0330) |
| 17, 19 | 660, 760 | 0x800 | integrated (PCI 6330) |
| other | | 0x400 | the ICD's own fallback |

The ICD installs class-specific state builders only for 0x400 and 0x800 [D:0x690170a9-0x690173bb]. The
two classes share the framing (Section 3) and most register meanings, but differ in several state words,
the viewport encoding and the texture combiner registers. CiukiOS implements both classes from their own
captures. The original SiS 315/315H (PCI 0310/0315) is not covered by this ICD: exact-chip item E1.

## 3. Queue framing

The 3D engine shares the command queue with the 2D engine (`Q_BASE_ADDR` 0x85C0, `Q_WRITE_PTR` 0x85C4,
`Q_READ_PTR` 0x85C8, `Q_STATUS` 0x85CC; [X:src/sis310_accel.h:173-176]). The queue holds a sequence of
records of 32-bit words. The ICD's own queue dump routine [D:0x6901a106-0x6901a4b4] decodes them exactly as
follows (it is the authoritative decoder for this section):

| First word | Record | Length |
| --- | --- | --- |
| `0x168F0000` | NIL (no operation) | 1 word [D:0x6901a190], also the queue padding word [X:sis310_accel.h:184] |
| `(w & 0x1FF00000) == 0x16800000`, `w >> 30 == 0` | single register write: header `0x16800000 | reg` (2D) or `0x36800000 | reg` (3D, bit 29), then one value | 2 words; consecutive single writes form a run [D:0x6901a3f2-0x6901a460] |
| `w >> 30 == 1` (`0x568A0000`, `0x768A0000`) | burst: header `0x568A0000 | reg` (`0x768A0000` with bit 29), second word `0x62100000 | n`, then `n` values for registers `reg, reg+4, ...` | `2 + n` [D:0x6901a370-0x6901a3f0]; builder [D:0x69019f68] |
| `w >> 30 == 2`, `w & 0xFFFF0000 == 0x968A0000` | 2D packet: second word `0x62100000 | n`, then `n` data words | `2 + n` [D:0x6901a207] |
| `w >> 30 == 2`, other (`0xB68A0000`) | 3D packet (vertex data): second word `0x62100000 | n`, then `n` words | `2 + n` [D:0x6901a246-0x6901a36b]; builder [D:0x69019f8c] |
| anything else | error | the ICD's decoder reports "Error command" |

The single-write, burst and 2D-packet headers match the public DDX constants `SIS_SPKC_HEADER`
0x16800000, `SIS_BURST_HEADER0/1` 0x568A0000/0x62100000, `SIS_PACKET_HEARER0` 0x968A0000 and `SIS_NIL_CMD`
[X:sis310_accel.h:179-184]. The 3D variants (bit 29 in the single-write and burst headers, the `0xB68A0000`
vertex packet) are established by [D] and [C]. Queue writes must be 128-bit aligned: the producer pads
with NIL words to a multiple of four words [X:sis310_accel.h:283-288].

The ICD builds its records in a private user buffer and hands the whole buffer to the display driver with
the private escape 0x1100, sub-command 0x0C ("CMD_DISPATCH", [D:0x690126e6-0x690127cc], 32-bit layout:
word 4 = dword count, word 5 = buffer address). The display driver, not the ICD, writes the hardware
queue. CiukiOS replaces that role with the kernel verifier and executor (Section 8).

The CiukiOS grammar (what the renderer emits and the verifier accepts) is the subset: NIL, 3D single
writes, the 3D vertex packet and the 2D fill packet of Section 7. Bursts and 2D single writes are refused.

## 4. Vertex packet

The vertex packet `0xB68A0000, 0x62100000 | n` carries `n` words: `n / size` vertices of `size` words,
where `size` is field [25:20] of register 0x8AE0 [D:0x6901a3fc: the ICD's decoder reads exactly this field
to group the packet data]. Every vertex is (all [C], scenes `tri`, `tex`, `texmodes`, both classes):

| Words | Content | 0x8AAC | 0x8AB0 | 0x8AE0 |
| --- | --- | --- | --- | --- |
| 0-2 | x, y, z (IEEE binary32, object coordinates) | | | |
| 3 | colour, A8R8G8B8 (`0xFFFF0000` is opaque red) | `0x0F` | `0x00006210` | `0x00400000` (4 words) |
| 4-5 | s, t (binary32), texture unit 0 | `0x3F` | `0x00986210` | `0x00600000` (6 words) |

0x8AAC is the component-enable mask and 0x8AB0 the component-format word; only the two layouts above are
used by CiukiOS. Primitives are independent lists: a quad was sent as two triangles (six vertices) [C:tex].

Register 0x8AE8 selects primitive and shading [C:lines, blends]:

| 0x8AE8 | Class 0x400 | Class 0x800 |
| --- | --- | --- |
| triangle list, smooth | `0x41B06088` | `0x41B02008` |
| triangle list, flat | `0x31B06088` | `0x31B02008` |
| line list | `0x41B060A4` | `0x41B02024` |
| point list | `0x11B060A0` | `0x11B02020` |

Bits [31:28] are the shading/primitive mode (4 smooth, 3 flat, 1 point) and the low byte the primitive
type; both classes differ only in bits [15:8].

## 5. Transform and viewport

The engine transforms vertices itself. Registers 0x95A0-0x95DC hold a 4x4 matrix in column-major order
(binary32) [C:tri, persp]; 0x95E0-0x9630 hold an identity matrix and are re-sent unchanged by every draw
[C]. 0x9408-0x941C hold the viewport mapping, and 0x8B64/0x8B68 the clip rectangle. The ICD computes them
from the GL state as follows (window of height H; GL viewport x0, y0, w, h; depth range n, f):

| Register | Class 0x400 | Class 0x800 |
| --- | --- | --- |
| 0x95A0-0x95DC | `S * P * MV`, with `S` mapping x, y and z from [-1,1] to [0,1] | `Sz * P * MV`, with `Sz` mapping only z to [0,1] |
| 0x9408 (x scale) | `w` | `w / 2` |
| 0x940C (x offset) | `x0 - 0.5` | `1.5 * 2^19 + x0 + w/2 - 0.5` |
| 0x9410 (y scale) | `-h` | `-h / 2` |
| 0x9414 (y offset) | `H - y0 - 0.5 - 2^-11` | `1.5 * 2^19 + H - y0 - h/2 - 0.5` |
| 0x9418, 0x941C | `f - n`, `n` | `f - n`, `n` |
| 0x8D68, 0x8D6C, 0x8D70, 0x8D74 | not written | clip y min, y max, x min, x max as binary32 |

[C:viewport, both classes; persp gives the projection columns; tri320 the window size]. The class 0x800
offsets are binary32 values above 2^19 (an ulp of 1/16). Clip register format: bits [25:13] minimum,
bits [12:0] maximum, both inclusive, pixel coordinates with the origin at the top-left; 0x8B64 is y, 0x8B68
is x [C:scissor, viewport]. The ICD sets the clip to the viewport intersected with the scissor box. The
context initialisation writes `0x60000000` to 0x8B64 before any clip is known [C]. Lighting registers
0x9A10-0x9AAC are written with constants by every draw (materials and the light-model ambient, unused when
the vertex colour is supplied) [C].

## 6. State registers

| Register | Field | Meaning | Evidence |
| --- | --- | --- | --- |
| 0x8B00 | per class base | enable word: class 0x400 base `0x000000A0`, class 0x800 base `0x20210084` | [C] |
| | bit 1 | blending | [C:blends] |
| | bit 3 | fog (not used by CiukiOS) | [C:fog] |
| | bit 11 | face culling (not used by CiukiOS: culling is done before submission) | [C:blends] |
| | bits 12, 10, 9 (`0x1600`) | texture unit 0 enable | [C:tex] |
| | bit 17 | alpha test | [C:blends] |
| | bit 19 | depth test | [C:zfuncs] |
| | bit 20 | depth write | [C:zfuncs] |
| | class 0x800 bits 15, 5 | flat shading (with 0x8AE8) | [C:blends] |
| 0x8B04 | per class | class 0x400 `0x02592140` (+ bit 17 when textured, + bit 14 when a colour mask is set); class 0x800 `0x06802040` (+ bit 17 textured, + bit 14 colour mask) | [C] |
| 0x8B08 | [11:0] | depth pitch in 32-bit words | [C:pitch] |
| | [18:16] | depth function, `GL_NEVER..GL_ALWAYS` minus 0x200 | [C:zfuncs] |
| | bit 23 | 32-bit depth (24/8 and 32-bit formats); clear for 16-bit depth | [C:pf6, pf10] |
| | [31:24] | `0xF0` | [C] |
| 0x8B0C | | `0xFFFFFFFF` (written twice per draw) | [C] |
| 0x8B14 | | depth buffer address / 4 | [C:pitch, VM base sweep] |
| 0x8B18 | [26:24] | alpha function, `GL_NEVER..GL_ALWAYS` minus 0x200 | [C:blends] |
| | [23:16] | alpha reference, 0-255 | [C:blends] |
| 0x8B20 | [11:0] | colour pitch in 32-bit words | [C:pitch, tri320] |
| | [23:16] | colour format: `0x33` A8R8G8B8, `0x00` R5G6B5 | [C:bpp16] |
| | [31:24] | `0x0C` | [C] |
| 0x8B24 | | colour write mask, one byte per channel A, R, G, B (`0xFF` writes) | [C:blends colormask] |
| 0x8B28 | | colour buffer address / 2 | [C:pitch, VM base sweep] |
| 0x8B3C | | fog colour (not used by CiukiOS) | [C:fog] |
| 0x8B5C | [7:4], [3:0] | source and destination blend factor: 0 ZERO, 1 ONE, 2 SRC_COLOR, 3 ONE_MINUS_SRC_COLOR, 4 SRC_ALPHA, 5 ONE_MINUS_SRC_ALPHA, 6 DST_ALPHA, 7 ONE_MINUS_DST_ALPHA, 8 DST_COLOR, 9 ONE_MINUS_DST_COLOR, 10 SRC_ALPHA_SATURATE; bit 20 set while blending | [C:blends, all eight pairs] |
| 0x8B60 | | `0` (written with 0x8B5C) | [C] |
| 0x8BA0 | [31:24] | texture format: `0x73` A8R8G8B8, `0x60` R5G6B5 | [C:texmodes] |
| | [17:16], [21:20] | wrap: `3` repeat (s, t) at [17:16], `3` clamp at [21:20] | [C:texmodes] |
| | [15:0] | class 0x400 `0x0004`, class 0x800 `0x0001` | [C] |
| 0x8BA4 | | filter: `0` nearest, `0x00048000` linear (minification and magnification) | [C:tex, texmodes] |
| 0x8BA8 | | texture size: class 0x400 `(width << 12) | height`; class 0x800 adds `0x01000000` | [C:tex, texmodes] |
| 0x8BB4 | | texture environment colour | [C] |
| 0x8BB8 | | texture address (bytes) | [C:texmodes] |
| 0x8BE8 | | `0x0C010000` | [C] |
| 0x8D34, 0x8D44 | | class 0x400 colour/alpha combiner of unit 0 as captured per environment: untextured `0x60510500/0x18C6A000`; MODULATE `0x50560500/0x50D83000`; REPLACE `0x60510500/0x60C43000`; DECAL `0x61469401/0x50C43000`; BLEND `0x21461401/0x50D83000` (not used by CiukiOS); MODULATE with R5G6B5 `0x50560500/0x50C43000`. Read as separate words: colour `0x50560500` Cf*Ct, `0x60510500` Ct, `0x61469401` Cf*(1-At)+Ct*At; alpha `0x50D83000` Af*At, `0x60C43000` At, `0x50C43000` Af | [C:texmodes] |
| 0x8DB0, 0x8DB4 | | class 0x800 colour combiner of unit 0: MODULATE `0x00002101/0x0A068080`, REPLACE `0x01002101/0x0C008080`, DECAL `0x01006101/0x0AE686A6` | [C:texmodes] |
| 0x8DF0, 0x8DF4 | | class 0x800 alpha combiner of unit 0: Af*At `0x00002101/0x0A068080`, At `0x01002101/0x0C008080`, Af `0x01002101/0x0A008080` | [C:texmodes, R5G6B5] |

The ICD re-sends a complete state block before every primitive batch, followed by a class-specific flush
sequence, the vertex packet and an end sequence [C:tri, both classes]:

- class 0x400, before the packet: 0x8B04 = `state | 0x00208000`, 0x8B04 = `state`, eight writes 0x8B00 =
  `enable | 0x40200040`, 0x8B00 = `enable`; after the packet: four writes 0x8D60 = `2`, then the same
  flush.
- class 0x800, before the packet: 0x8B04 = `state`, four writes 0x8B00 = `enable | 0x40`, 0x8B00 =
  `enable`; after the packet: 0x8D60 = `3`, then the same flush.

The exact effect of these sequences is not documented; CiukiOS reproduces them word for word (exact-chip
item E3).

Registers with one fixed value [C: identical in every capture of the class]. CiukiOS writes exactly these
values and the verifier refuses any other:

| Register | Class 0x400 | Class 0x800 | Where |
| --- | --- | --- | --- |
| 0x8A84 | `0x04000000` | `0x84060000` | initialisation and every draw |
| 0x8A88 | `0x3F800000` | `0x3F800000` | every draw |
| 0x8A8C, 0x8AA4, 0x8AA8, 0x8AD4, 0x8AD8 | - | `0x40000000`, `0x0000FFFF`, `0`, `0`, `0` | class 0x800 draws |
| 0x8ADC, 0x8AE4, 0x8AB4 | `0` | `0` | every draw |
| 0x8B38 | `0x00008000` | `0x00008000` | initialisation |
| 0x8B90, 0x8B94, 0x8B98 | `0x00F0F0F0`, `0x0000F0F0`, `0xF1111F1F` | `0xFE000000`, `0x0000F0F0`, `0xF1111F1F` | every draw |
| 0x8B9C, 0x8D78, 0x8D7C, 0x8D80, 0x8E90, 0x9900 | - | `0xFE000031`, `0x3F800000`, `0x42800000`, `0x3F800000`, `0xF8000018`, `0` | class 0x800 draws |
| 0x8C00, 0x8C60, 0x8CC0 | `0x00030000` | `0x00030000` | initialisation (units 1-3) |
| 0x8C04, 0x8C08, 0x8C64, 0x8C68, 0x8CC4, 0x8CC8, 0x8D30 | `0` | `0` | initialisation |
| 0x8D38, 0x8D3C, 0x8D40 | `0x14515400` | `0x14515400` | initialisation (units 1-3 combiners) |
| 0x8D48, 0x8D4C, 0x8D50 | `0x18C6A000` | `0x18C6A000` | initialisation |
| 0x8D60 | `2` | `3` | end and flush sequences |
| 0x8D90-0x8DAC, 0x8DB8, 0x8DF8 | - | `0` | class 0x800 texture state |
| 0x8DBC, 0x8DFC | - | `0x00008080` | class 0x800 texture state |
| 0x9400 | `0` (initialisation), `0x20` (draws) | `0` | |
| 0x9404 | `0x0002A808` | `0x00135008` | |
| 0x9940, 0x994C, 0x9944, 0x9948 | - | `0x3F800000`, `0x3F800000`, `0`, `0` | class 0x800 initialisation |
| 0x9A00, 0x9A04 | `0x00004000`, `0xFFFFF000` | same | every draw |
| 0x9A10, 0x9A14, 0x9A18 | `0x434C0000` (204.0) | same | lighting constants |
| 0x9A20, 0x9A24, 0x9A28 | `0x424C0000` (51.0) | same | |
| 0x9A1C, 0x9A2C, 0x9A3C, 0x9A4C | `0x000000FF` | same | |
| 0x9A30, 0x9A34, 0x9A38, 0x9A40, 0x9A44, 0x9A48, 0x9A50, 0x9A54, 0x9A58, 0x9A5C | `0` | same | |
| 0x9AA4, 0x9AA8, 0x9AAC | `0x3E4CCCCE` (0.2) | same | light-model ambient |
| 0x95E0-0x9630 | `0x3F800000` at every fourth register from 0x95E0, `0` elsewhere | same | identity, every draw |

The context initialisation block (first dispatch of every context) is a fixed list of 56 (class 0x400)
and 60 (class 0x800, without 0x8AC0) writes; CiukiOS emits it at the start of every submission from its own table in
`sis315_emit.c`. Class 0x800 also writes 0x8AC0 with the AGP vertex buffer address; CiukiOS uses no AGP
vertex buffer, does not write 0x8AC0 and the verifier refuses it (exact-chip item E4).

## 7. Clear (2D fill packet)

The ICD clears colour and depth with the 2D engine through a 2D packet `0x968A0005, 0x62100006` and six
data words [C:clear, depth]. Their meaning follows the public 2D register layout [X:sis310_accel.h:118-140]
in order: `DST_Y << 16 | DST_X` (0x820C), `DST_ADDR` (0x8210), `DST_HEIGHT << 16 | DST_PITCH` (0x8214),
`RECT_HEIGHT << 16 | RECT_WIDTH` (0x8218), `PAT_FGCOLOR` (0x821C) and the command word (0x823C): ROP
`0xF0` (pattern copy) in bits [15:8] and the colour depth in bits [17:16] (`2` 32-bit, `1` 16-bit, as the
DDX's `SiS310_AccelDepth`). A depth clear is a 16-bit or 32-bit fill of the depth surface with the clear
value.

## 8. Addresses and the VM base

Surface addresses in 0x8B14, 0x8B28, 0x8BB8 and the 2D packet are `VM base + offset`, where `offset` is the
surface's position in video memory and `VM base` the value the display driver returns for escape
sub-command 0x13 ("CMD_GET_VM_BASE") [D:0x6900cf04; C: sweeping the returned value moves every address by
the same amount]. What the real display driver returns is not observable without it: CiukiOS uses
`VM base = 0` (engine addresses are video-memory offsets, as for the public 2D engine,
[X:sis310_accel.h:302-307]); exact-chip item E2.

## 9. Interoperability harness (not shipped)

The captures were made by a CiukiOS-written i386 Linux host program that maps the ICD at its preferred
base, provides its own implementations of the 111 Windows imports, a minimal DirectDraw 7 object model over
a simulated video memory, and a stand-in for the display driver's private escape 0x1100 (sub-commands
0x0C dispatch, 0x0D/0x11 engine enable and mode, 0x0F chip type, 0x12/0x15 AGP, 0x13 VM base, 0x17 engine
registers). It then calls the exported `Drv*` entry points and draws through the returned GL dispatch
table. The harness, the binaries and the captures stay in the ignored `build/sis315re/` tree; the CiukiOS
tree keeps only this specification and the implementation. Scenes: clear, tri (Gouraud triangle), depth
(16/24/32-bit, eight functions, mask), blends (eight factor pairs, eight alpha functions, colour mask,
flat, cull), fog, tex/texmodes (A8R8G8B8 and R5G6B5, nearest/linear, repeat/clamp, four environments),
lines, points, scissor, viewport/depth range, perspective, window sizes 256x256 and 320x200, pitch 1024
and 2048, display depth 32 and 16 bits.

## 10. Exact-chip items

| Id | Item |
| --- | --- |
| E1 | SiS 315/315H (PCI 0310/0315, ICD class 0x200): no 3D builders in either ICD build; grammar unknown |
| E2 | the engine's VM base (Section 8) |
| E3 | the effect of the per-batch flush and end sequences (Section 6) and of the fixed context words |
| E4 | whether class 0x800 needs 0x8AC0 (AGP vertex buffer base) when vertices are sent in the queue |
| E5 | that the clip rectangle 0x8B64/0x8B68 bounds every pixel write of the 3D engine, including the hardware clipper's guard band (the verifier relies on it) |
| E6 | that the in-queue vertex packet is accepted in "packet mode" without the AGP vertex buffer on both classes |
| E7 | fog, culling, stencil, multitexture, mipmaps and the remaining texture formats (not used by CiukiOS) |
| E8 | 3D idle and reset: `Q_STATUS` bits 28/25 (3D idle, 3D queue empty) as the DDX documents [X:sis310_accel.h:192-204]; reset effect on the 2D engine |
| E9 | the texture pitch: the ICD writes texel rows at the DirectDraw surface pitch and no register carries a pitch, so the hardware rule is implied; CiukiOS uses only power-of-two textures whose rows are 64 bytes or more, where any alignment rule up to 64 bytes gives the same layout |
| E10 | the 32-bit depth layout (24-bit depth and 8-bit stencil or 32-bit depth) behind 0x8B08 bit 23; CiukiOS uses 16-bit depth only |
