# Intel740 3D instruction grammar (fx-i740 round 2)

Status: working specification derived for interoperability, 2026-11-28. Every item names its
evidence. Items that a capture or the disassembly cannot settle are listed in
"Exact-chip items" and in the hardware-support ledger (`display.intel.i740`).

## Legal basis and method

Owner decision 2026-11-28 (directive `fx-i740`, Round 2): the Intel740 3D grammar is derived from
Intel's publicly distributed Windows 98 i740 driver, for interoperability, under EU Directive
2009/24/EC art. 6 (decompilation for interoperability) as implemented in Italy by art. 64-quater of
Law 633/1941. Only the information needed to drive the chip from CiukiOS is recorded here; no
vendor code, table or string is copied into the tree. The driver files are untrusted data kept in
`build/downloads/i740-vendor/` (ignored by git, never committed or redistributed) and run only
inside the host capture harness.

Inputs (retrieved 2026-11-28 from the shot.org mirror of Intel's driver archive,
`https://shot.org/mirrors/misc/mindcandydvd.com/pub/drivers/Intel/i740/`):

| Archive | SHA-256 | Use |
| --- | --- | --- |
| `PV40_9x.exe` (Intel740 Windows 95/98 driver PV4.0, 1999-06-14, zip SFX) | `e11e14f74ee19c00d355da8c6d0bdf233208c070b375b4fc7dc1634205fa3b22` | primary: captures and disassembly |
| `pv3_2w.exe` (PV3.2, 1998-12) | `0463706f1252d65556b3d051b8df0817e371e50456f9f69d7fd252ae8c059a59` | cross-check (same file set) |
| `21WIN9X.exe` (PV2.1, 1998-08) | `3dbe7ea522b9ba09d240730734c23d18b65de897a8163a4338bcb1cb97d5b136` | cross-check |
| `20_WINNT.exe` (NT 4.0 PV2.0) | `712b5b692b2690cbbc6089e8f55575a7976bc1026977d7113a16c28f903eb0b0` | not used yet |

Files of PV4.0 that matter (SHA-256 of the extracted members):

| File | Role | SHA-256 |
| --- | --- | --- |
| `gfxglicd.dll` | OpenGL ICD (SGI sample-implementation core, `Drv*` exports) | `5be1f70ad96290a4f9106caae3cc3c4750bfe31f1f860d39313206fe3fb693d8` |
| `gfxgldev.dll` | i740 "Raster" layer: builds every 3D instruction (`RasterCreateContext` ...) | `5f210bf0e360e5d17924603617e54dfca7b8f3a3030e5c004b6434240cc83d0a` |
| `gfxdd32.dll` | DirectDraw/Direct3D HAL; owns the DMA buffers (`__glDrv*` exports) | `3d7bd375fbb4674c70ebdd180c3d89feb4464708e84f4f009a526bac93cd20d9` |

Dynamic analysis: `tests/host/i740_vendor/` is an i386 PE loader with Win32 shims (Windows 98
`GetVersion`, TLS at TEB+0x88, `GetpWin16Lock`/`_EnterSysLevel`/`_LeaveSysLevel` by KERNEL32
ordinal, emulated CR0/CR4 reads, executable heap) that loads `gfxglicd.dll` and `gfxgldev.dll`,
replaces `gfxdd32.dll` by a recorder of the eight `__glDrv*` entry points, emulates the
DirectDraw objects with the DirectX 5 DDK surface records, and drives GL scenes through the ICD
dispatch table. Each DMA buffer the raster layer submits is recorded. Static analysis: llvm-objdump
of the three DLLs; addresses below are image-base virtual addresses (`gfxgldev` 0x10000000,
`gfxdd32` 0xB00B0000, `gfxglicd` 0x10000000). Evidence tags: **C:scene** = capture of that scene;
**D:addr** = disassembly at that address.

## Transport

- The raster layer fills 8 KiB buffers that `__glDrvDmaBufs(ctx, flags, bufs[8], counts[])`
  hands out (flags bit 0) and submits (bit 1) with dword counts; bit 3 waits for the context's last
  fence, bit 2 kicks (D:B01077C0, B01076F0, B01075B0).
- `gfxdd32` chains submitted buffers: it pads the tail of each buffer with `0xA0000000` until the
  next write position is qword aligned, writes one more `0xA0000000`, then the batch-buffer
  instruction `0x80020000 | (qwords - 1)` and the bus address of the next buffer (D:B0107638..B0107673).
  Instructions are therefore qword granular.
- The first buffer of a chain is started by writing the same two dwords
  (`0x80020000 | (qwords-1)`, bus address) into the low-priority FIFO window (D:B00BA450). A
  three-dword `0x80000001, address, value` instruction stores a fence counter to memory (D:B00BA4D0);
  `glDrvOutVal` returns the stored value (D:B01078E0).
- `__glDrvProcessAttach` returns the linear address of the start of local video memory; buffer
  addresses in instructions are `DirectDraw fpVidMem - that base`, i.e. local-memory byte offsets
  (C:triangle, D:10003042).
- Textures live in AGP memory obtained with `__glDrvAgpAlloc(ctx, size, &bus)`; texture addresses
  in instructions are AGP bus addresses (C:texture).

CiukiOS does not use the batch-buffer path (see "Execution in CiukiOS").

## Instruction header

Bits 31:29 select the client (D: every emitter; C: all scenes):

| Client | Header | Length (dwords) | Meaning |
| --- | --- | --- | --- |
| 0 | `kind << 16 \| n` | `2 + n` | 3D primitive: second dword `count - 1`, then `n` dwords of vertices |
| 1 | `0x20RR0000 \| v` (RR < 0x80) | 1 | 3D state register RR := 16-bit value v |
| 1 | `0x20RR0000 \| (len-2)` (RR >= 0x80) | `len` | 3D state record RR with `len-1` data dwords |
| 2 | `0x40RR0000 \| (len-2)` | `len` | bulk state load (stipple, palette) |
| 3 | `0x6000000A` | 12 | 2D BLT packet (BR00..BR09 as in the XFree86 `i740_accel.c` packet) |
| 4 | `0x8008xxxx` | 1 | pipeline flush (opens and closes every submission, C:all) |
| 4 | `0x80000001` | 3 | store dword: address, value (fence) |
| 4 | `0x80020000 \| (q-1)` | 2 | batch buffer: q qwords at the bus address that follows |
| 5 | `0xA0000000` | 1 | no-op (qword padding) |

The length rule for client 1 records (`RR & 0x80`) and client 2 is "low 16 bits = total - 2"
(`0x20810001`: 3 dwords, `0x20840000`: 2, `0x40000020`: 34; C:triangle, C:stipple, C:fog).

## Primitives (client 0)

| kind | Primitive | Vertices per primitive | Evidence |
| --- | --- | --- | --- |
| 0 | triangle list | 3 | C:triangle, C:strip (strips are emitted as lists), D:100012D1 (`n*24` dwords) |
| 1 | line list | 2 | C:lines, C:points (points become 0.5-pixel diagonal lines), D:100012C1 (`(n+0x1000)<<4`) |

`n` (bits 15:0) is the vertex dword count (`24 * triangles` or `16 * lines`); the second dword is
`primitives - 1`. A vertex is eight dwords, the Direct3D `D3DTLVERTEX` layout (C:all):

| Dword | Field |
| --- | --- |
| 0, 1 | x, y: IEEE single, pixels from the top-left of the colour buffer; the driver subtracts 1/256 from y |
| 2 | z: IEEE single in [0, 1] |
| 3 | rhw (1/w): IEEE single, 1.0 for orthographic |
| 4 | diffuse: A8 R8 G8 B8; the driver scales channels to the buffer precision (x248 for 5 bits, x252 for 6) |
| 5 | specular: A8 = fog factor (255 = no fog), R8 G8 B8 specular (0 in every capture) |
| 6, 7 | u, v: IEEE single, normalised (repeat beyond 1.0); not swapped for tall textures |

Vertex alpha is filled only when blending or alpha test is on (C:blend, C:alphatest vs C:triangle).
Flat shading and face culling are done by the driver (C:flat replicates the provoking colour; C:cull
drops the culled triangle).

## State registers (client 1, RR < 0x80)

Default values are those the raster layer's context initialisation emits (D:1000FDCF..1000FFBB,
D:1000FFDB..1001006B) and every capture's first state block. Meanings come from the scenes that
change them.

| RR | Default | Meaning (evidence) |
| --- | --- | --- |
| 00 | 000F | dither: 000F on, 0000 off (C:dither) |
| 03 | 0000 | Z test enable (C:depth, C:funcs) |
| 04 | 0002 | bit 0 Z write enable (set with the test and a true depth mask; C:funcs DepthMask); bit 1 always set |
| 05 | 0000 | alpha test enable (C:alphatest) |
| 06 | 0000 | blend enable (C:blend) |
| 07 | 0000 | fog enable (C:fog, C:fogexp); the factor comes from the vertex specular alpha |
| 09 | 0000 | polygon stipple enable (C:stipple) |
| 0A | 0004 | texture mip mode: 0004 none or nearest mip, 0000 linear mip (C:tex_*) |
| 0D | 0000 | texture enable (C:texture) |
| 0E | 0001 | texture address mode U: 1 wrap, 3 clamp (D3DTADDRESS numbering; C:texture, C:tex 64x64) |
| 0F | 0001 | texture address mode V (same values) |
| 10 | 0001 | minification filter: 1 nearest, 2 linear, 3 nearest-of-mip, 4 linear-of-mip (C:tex_*) |
| 11 | 0001 | magnification filter: 1 nearest, 2 linear (C:texture, C:tex_*) |
| 12 | 0003 | texture blend: 3 modulate, 2 decal, 0 replace (C:texture, C:tex_* REPLACE/DECAL) |
| 13 | 0078 | with mip mode: 0078 none or nearest mip, 0070 linear mip (C:tex_*) |
| 15 | 0002 | source blend factor, D3DBLEND numbering 1 ZERO .. 11 SRCALPHASAT (C:blend, C:blendall) |
| 16 | 0001 | destination blend factor, same numbering (C:blend, C:blendall) |
| 18 | 0002 | Z compare function, D3DCMP numbering 1 NEVER .. 8 ALWAYS (C:funcs) |
| 19 | 0000 | alpha reference, 8 bits; the driver writes round(255 a) & 0xF8 (C:funcs, C:alphatest) |
| 1A | 0008 | alpha compare function, D3DCMP numbering (C:funcs) |
| 01, 02, 08, 0B, 0C, 14, 17, 1B, 1C, 1D, 1E, 1F, 20, 21..26 | 0000 except 17=1, 1B=3, 1E=2, 20=1 | not changed by any GL 1.1 scene; emitted with these values only (exact-chip items) |

GL to hardware mapping used by the driver: blend factors ZERO 1, ONE 2, SRC_COLOR 3,
ONE_MINUS_SRC_COLOR 4, SRC_ALPHA 5, ONE_MINUS_SRC_ALPHA 6, DST_ALPHA 7, ONE_MINUS_DST_ALPHA 8,
DST_COLOR 9, ONE_MINUS_DST_COLOR 10, SRC_ALPHA_SATURATE 11; with no destination alpha the driver
substitutes DST_ALPHA by ONE and ONE_MINUS_DST_ALPHA and SRC_ALPHA_SATURATE by ZERO (C:blendall).
Compare functions NEVER 1, LESS 2, EQUAL 3, LEQUAL 4, GREATER 5, NOTEQUAL 6, GEQUAL 7, ALWAYS 8.

## State records (client 1, RR >= 0x80)

| RR | Dwords | Layout | Evidence |
| --- | --- | --- | --- |
| 80 | 4 + levels | `levels`, `format`, `log2 short << 16 \| log2 long`, one AGP bus address per level | C:texture, C:tex_* |
| 81 | 3 | colour buffer: local offset, `info` | C:triangle, C:size_*, D:10003042 |
| 83 | 3 | Z buffer: local offset, pitch in qwords | C:triangle, C:size_*, D:10002A95 |
| 84 | 2 | fog colour, R8 G8 B8 in bits 23:0 (the driver truncates to the buffer precision) | C:fog |

Colour buffer `info` (D:10003054..1000308F; C:size_64x64 0x04221E10, 100x50 0x04341819,
32x200 0x04126208): bits 8:0 = ceil(pitch_pixels / 4) - 1; bits 16:9 = ceil(height / 4) - 1;
bits 25:17 = pitch in qwords; bit 26 = 1. Buffer offsets are qword aligned in every capture;
the driver compensates a sub-qword phase through the vertex x bias (D:100030A7), which CiukiOS
does not use (it requires qword-aligned buffers).

Texture `format` (texel bytes inspected in the capture's AGP memory, C:fmt_*):

| Bits 31:16 | Texels | Palette |
| --- | --- | --- |
| 028C | RGB 5-6-5, 16 bits | - |
| 0294 | ARGB 4-4-4-4, 16 bits | - |
| 028B | 8-bit index | RGB 5-6-5 entries |
| 0293 | 8-bit index | ARGB 4-4-4-4 entries |
| 0312 | 4-bit index (low nibble first) | ARGB 4-4-4-4 entries |

Bits 15:0 are `0x0100` when width >= height and `0x0300` when height > width (C:tex 4x32, 8x64,
8x16). Texture memory layout (C: index-encoded RGB565 uploads of 16x16, 8x8, 32x4, 64x8, 4x32,
8x64, 8x16): the image is stored with its longer side horizontal (a tall image is transposed and
flagged with bit 9; vertex u/v are not swapped), in 8-byte-wide column strips; strip k holds bytes
`8k .. 8k+7` of every row, rows consecutive; the strip stride is `max(rows, 32) * 8` bytes. Mip
levels follow each other (C:tex 64x64, levels at +0x2000, +0x800, +0x400, +0x200, +0x100, +0x100).

## Bulk loads (client 2)

| RR | Body | Meaning | Evidence |
| --- | --- | --- | --- |
| 00 | 1 + 32 dwords: 0, then the 32x32 pattern rows | polygon stipple | C:stipple |
| 01 | 1 + n dwords: first index (0), then n entries (16 bits each in the low half) | texture palette | C:fmt_0x1909/0x1906/0x190a |

## 2D packet in the 3D stream (client 3)

Clears are 2D colour fills inside the same stream (C:clear, C:cleardepth, D:100032B9): `0x6000000A`,
BR00 = destination pitch << 16, BR01 = fill value (16-bit colour or depth), 0, 0,
BR04 = `0x010C00F0` (`DYN_DEPTH_16BPP | SOLID_PAT_SELECT | PAT_IS_MONO | ROP F0`, names from
XFree86 `i740_reg.h`), 0, 0, destination offset, 0, 0, `height << 16 | width_bytes`. The swap is a
DirectDraw blit back to front (C:swap), i.e. the display owner's 2D copy.

## Execution in CiukiOS

The CiukiOS i740 owner does not hand the chip AGP batch buffers: it copies a verified stream and
writes it through the LP FIFO window (`LP_FIFO` 0x1000, depth 16, `LP_FIFO_COUNT` 0x3040 as the
XFree86 `WAIT_LP_FIFO`), the path the 2D owner already uses for the same 12-dword 2D packet. Clients
may not send client 4 instructions other than the flush; the kernel emits none either. Texture
addresses in a client stream must lie in the texture range the owner grants.

## Exact-chip items

1. 3D client words written directly to `LP_FIFO` execute as they do from a batch buffer (the vendor
   path always uses DMA). Needed by the CiukiOS executor.
2. Whether textures may live in local memory (the vendor driver uses AGP only; the PCI i740 boards
   and CiukiOS without an AGP GART need local textures). Address-space bit or range unknown.
3. Meanings of registers 01, 02, 08, 0B, 0C, 14, 17, 1B..1F, 20..26 (emitted at their defaults).
4. Alpha reference low three bits; colour-buffer `info` bit 26; texture `format` bit 8.
5. Behaviour on a malformed instruction (`INST_PARSER_ERROR` in IIR) and how to recover.
6. Bulk palette entry width beyond the 16-bit values seen.
