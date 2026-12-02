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
| `PV40V_9x.exe` (PV4.0 variant) | `abf8dbed46e0b2972f1dfd217c5521602cca76e0452e8a7640d1ec195f7a8d95` | round 3: INF device list |
| `pv30w_nt.exe` (NT 4.0 PV3.0) | `3b190b5ad802bd94760ef535b5d91c7e37dbe51fd0b8a4c5db7e988c6a223d3d` | round 3: INF device list |
| `740_PV1_5_Win9x.exe` (PV1.5) | `b4d8bb35beb931f37af2e6b70918e76ff236ba61de8cda9b95ba4b26b3743a6f` | round 3: INF device list |
| `win2k10.exe` (Windows 2000 1.0) | `f7c8d09f3b415dda21979f97cdd4b932a1066cdb477fa2422b23ad6c63377155` | round 3: INF device list |

Files of PV4.0 that matter (SHA-256 of the extracted members):

| File | Role | SHA-256 |
| --- | --- | --- |
| `gfxglicd.dll` | OpenGL ICD (SGI sample-implementation core, `Drv*` exports) | `5be1f70ad96290a4f9106caae3cc3c4750bfe31f1f860d39313206fe3fb693d8` |
| `gfxgldev.dll` | i740 "Raster" layer: builds every 3D instruction (`RasterCreateContext` ...) | `5f210bf0e360e5d17924603617e54dfca7b8f3a3030e5c004b6434240cc83d0a` |
| `gfxdd32.dll` | DirectDraw/Direct3D HAL; owns the DMA buffers (`__glDrv*` exports) | `3d7bd375fbb4674c70ebdd180c3d89feb4464708e84f4f009a526bac93cd20d9` |
| `GFX.vxd` | kernel driver; allocates the DMA blocks (round 3) | `736634cc6f02fb38d0919ebd2106a62293d6d435d0eb034f36b3d01f43c6a4cd` |
| `gfx.inf` | installation; device list (round 3) | `c507473f11fb4eb81324a1947e16810cb8ad4108087404866f265ff002539bf5` |
| `readme.txt` | system requirements (round 3) | `5d0c9f304d9fe81eb73289d0e1526dc7ea4289ab03829bde072c7b6cad61ea96` |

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

- Where the DMA buffers live (fx-i740 round 3): `gfxdd32` takes them in 128 KiB blocks
  (D:B00EDE18, `0x20000`) from `\\.\GFX` (GFX.vxd) through `DeviceIoControl` code `0x0A`
  (D:B00BD580; code `0x0D` frees, D:B00BD620), which returns the block's linear address and its
  physical address (stored at block + `0x1FFF8`, D:B00EDE33); the 8 KiB buffers are carved from the
  block (D:B01071F4..B0107233, step `0x2000`). The only physically contiguous allocation in GFX.vxd
  is `_PageAllocate(n, PG_SYS, 0, 0, 0, maxPhys 0x100000, &phys, PAGEZEROINIT | PAGEUSEALIGN |
  PAGECONTIG | PAGEFIXED)` (GFX.vxd file offset 0x556B..0x5583, VMM service `0x00010053`):
  batch buffers are fixed, contiguous **system** pages fetched by physical address, not AGP memory.
  Each block starts with a store-dword instruction (D:B00EDDDE).
- Driver coverage (fx-i740 round 3): every Intel package retrieved (PV1.5, PV2.1, PV3.2, PV4.0,
  PV4.0V for Windows 9x; NT 4.0 PV2.0 and PV3.0; Windows 2000 1.0) binds only `PCI\VEN_8086&DEV_7800`
  in its INF (`gfx.inf`/`gfxw.inf`/`i740nt5.inf`), and the PV4.0 readme requires a 440LX/BX/GX-class
  AGPset. The PCI boards (8086:00d1, e.g. Real3D StarFighter PCI) are not driven by Intel's driver:
  their board vendor put on-card texture memory behind its own PCI-to-AGP bridge so that the i740,
  which textures only from AGP memory, finds it there (Microprocessor Report 12(2), 1998-02-16,
  https://www.cecs.uci.edu/~papers/mpr/MPR/19980216/120201.pdf; https://vintage3d.org/i740.php).

CiukiOS uses the same batch-buffer path (see "Execution in CiukiOS").

## AGP mode and texture budget (round 4)

Intel's package installs its own GART helper, `vgartd.vxd` ("VGARTD - GART services VxD", 25 106
bytes, 1999-03-19, SHA-256 `a6d8293db29032770051046401ce9d900a6d5386bb9d2a703c46ef435c2d7d57`,
a static VxD registered by `gfx.inf` `[VGARTD.AddReg]`). It is a linear executable; addresses
below are the image laid out with object *n* at `n * 0x100000` and its internal fixups applied
(**V:addr**), and GFX.vxd the same way (**G:addr**). Neither VxD writes the bridge's aperture size.

- **AGP command** (V:301458..30169F, called from V:301198 with the bridge and the device
  devnodes): both AGP status words are read through the capability list (V:3012BE); the rate is 2x
  when both report bit 1, else 1x when both report bit 0, else AGP is not enabled (only status bits
  1:0 are examined, so no 4x and no AGP 3.0 mode); the registry value `Force1XRate`
  (`HKLM\System\CurrentControlSet\Services\VXD\VGARTD`, read at V:500677, default 0) forces 1x
  (V:30152D); the request depth is the smaller of the two `RQ` fields (V:301598..3015B7); `SBA`
  (bit 9) is set in both command registers when both status words report it, else cleared
  (V:3015BA..3015F6); the rate goes into bits 1:0 and `AGP_ENABLE` (bit 8) into both command
  registers (V:3015FD..30164A); fast writes (bit 4) are never set. CiukiOS: `i740_agp_mode`
  (`i740_3d_owner.c`) computes the same command from the bridge status and the i740's own status
  (`ciuki_agp_info.device_mode`, a CiukiOS addition read as `agp_collect_device_status` reads it),
  and passes it with one rate bit to upstream `agp_generic_enable`, which programs both functions.
  `Force1XRate` is `display3d.cfg` `agp_rate=1x` since round 5 (lead decision 2026-11-28 item 2;
  default `auto`, Intel's default 0): read through `system_settings`, honoured by `i740_agp_mode`,
  written by `ciuki-update display3d` and the terminal `DISPLAY3D` like `agp=`; the record
  `[3d] i740 agp mode=... agp_rate=` names it.
- **Aperture size** (V:30321C): read from `APSIZE` (`0xB4`, low 6 bits; 0x3F 4 MiB, 0x3E 8, 0x3C 16,
  0x38 32, 0x30 64, 0x20 128, 0x00 256 MiB) and the base from BAR 0, as the BIOS set them; GFX.vxd's
  `DeviceIoControl` 0x13 (dispatch table G:100D4C, handler G:101E90 -> G:1036D0) returns the same
  size in bytes at offset 0x1C of its 0x6C-byte reply (offset `0x84 >> 2` on a VIA VT82C597).
  Linux `intel_configure` also keeps the BIOS size (it writes back the value `fetch_size` read).
- **Texture budget** (gfxdd32 0xB00BA890): `GlobalMemoryStatus`, `dwTotalPhys` rounded up to a
  MiB, less 12 MiB; at most the aperture size from IOCTL 0x13 (0xB00BD700); at least 2 MiB. Every
  AGP texture allocation (0xB00BA6B0) is admitted only while its page-rounded size fits in what is
  left of that budget, and pages are committed per allocation (`__glDrvAgpAlloc`). VGARTD keeps
  the same reserve on its own commits: `CommitOverhead` (registry, MiB, at most 256) or 0xC00 pages
  = 12 MiB by default (V:3011CD..30120C). CiukiOS: `i740_agp_texture_budget` gives the session's
  texture range that size (`pmm_total_usable()` pages for `dwTotalPhys`), also kept within
  agpgart's `memory_allowed` (`agp_find_max`, which refuses larger allocations anyway), the
  aperture and 256 MiB, rounded down to 1 MiB. The range is the window at the aperture base,
  reserved when the session opens; 1 MiB pieces are allocated and bound at their place on the
  first write into each (`gl3d_agp_commit`), as VGARTD's `_GARTReserve`/`_GARTCommit` split does;
  unbound entries point at agpgart's scratch page, so a texture read from a piece never written
  fetches that page. The pieces are freed after the session's idle proof.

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
| 08 | 0000 | specular enable: the vertex specular RGB is added after the texture blend (round 5: Intel's HAL writes D3DRENDERSTATE_SPECULARENABLE here, D:B00BF434; ShadeCaps D3DPSHADECAPS_SPECULARGOURAUDRGB, D:B0115B04); CiukiOS uses it for OpenGL's colour sum |
| 09 | 0000 | polygon stipple enable (C:stipple) |
| 0A | 0004 | texture mip mode: 0004 none or nearest mip, 0000 linear mip (C:tex_*) |
| 0D | 0000 | texture enable (C:texture) |
| 0E | 0001 | texture address mode U: 1 wrap, 3 clamp (D3DTADDRESS numbering; C:texture, C:tex 64x64) |
| 0F | 0001 | texture address mode V (same values) |
| 10 | 0001 | minification filter: 1 nearest, 2 linear, 3 nearest-of-mip, 4 linear-of-mip (C:tex_*) |
| 11 | 0001 | magnification filter: 1 nearest, 2 linear (C:texture, C:tex_*) |
| 12 | 0003 | texture blend: 3 modulate, 2 decal, 0 replace (C:texture, C:tex_* REPLACE/DECAL) |
| 13 | 0078 | LOD bias, signed 7 bits in 1/16 level: 0070 (-16) for linear mip, 0078 (-8) for none or nearest mip (C:tex_*); round 5: the HAL writes `clamp(16 (bias - 1), -64, 63)` for D3DRENDERSTATE_MIPMAPLODBIAS (D:B00BFA6A; see "Rasterisation and texture LOD") |
| 15 | 0002 | source blend factor, D3DBLEND numbering 1 ZERO .. 11 SRCALPHASAT (C:blend, C:blendall) |
| 16 | 0001 | destination blend factor, same numbering (C:blend, C:blendall) |
| 18 | 0002 | Z compare function, D3DCMP numbering 1 NEVER .. 8 ALWAYS (C:funcs) |
| 19 | 0000 | alpha reference, 8 bits; the driver writes round(255 a) & 0xF8 (C:funcs, C:alphatest) |
| 1A | 0008 | alpha compare function, D3DCMP numbering (C:funcs) |
| 01, 02, 0B, 0C, 14, 17, 1B, 1C, 1D, 1E, 1F, 20, 21..26 | 0000 except 17=1, 1B=3, 1E=2, 20=1 | not changed by any GL 1.1 scene; emitted with these values only (exact-chip items) |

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

fx-i740 round 3 (lead decision 1: copy the working sequence). The CiukiOS i740 owner
(`src/kernel/drivers/video/i740/owner.c`, `i740_3d_owner.c`, `i740_3d_exec.c`) copies the client's
stream once, verifies it whole, and lays it out as Intel's driver does: chained 8 KiB batch buffers
in one 128 KiB run of contiguous, pinned system pages (`pmm_alloc_contig`, `mm_pin`), each buffer
holding whole instructions and ending with the vendor's tail (a NOP to an odd count, one more NOP,
`0x80020000 | (q-1)` on a qword boundary, the next buffer's bus address; `q = (n+4)/2` for `n`
instruction dwords). The last buffer ends with the kernel's pipeline flush and the store-dword
fence `0x80000001, fence address, sequence`, padded to a qword. The kernel writes the first batch
instruction and its address into `LP_FIFO` after the XFree86 `WAIT_LP_FIFO(2)` rule, after the CPU
cache write-back (`wbinvd`, as `i810_dma_publish` and Linux `flush_agp_cache`), then waits for the
fence (cache written back before each read) and for the DDX's idle proof, within a 1 s budget; a
miss quarantines the engine. A single instruction is limited to 2044 dwords (one buffer less its
tail; the verifier refuses longer ones). Clients never send client 4 words other than the flush;
every batch, chain and fence word is the kernel's.

Textures live in an AGP range of Intel's texture budget (section "AGP mode and texture budget":
the bridge brought up with the i740 as requester, VGARTD's command, 2x where both sides report it),
committed in 1 MiB pieces through the agpgart port (`ciuki_agp_drm_alloc`/`bind`) on the first
write into each. `display3d.cfg` `agp=auto` (the default) means on for the i740, because Intel's
driver always textures from AGP memory; `agp=0` turns it off, `agp=1` on (round 4, lead decision
2026-11-28; the Savage keeps its default off). The client's uploads reach the range only through
the kernel (`CIUKI_DRM_AGP_TEXTURE`, `ciuki_agp_write`).
Without a range (agp=0, bring-up refused, or a PCI board) the session has no texture range and
the verifier refuses every texture record, so the renderer draws textured state through its
software fallback.

Texture memory inside the range is managed as Intel's raster layer manages it (round 5, section
"Texture memory management"), and the client's RAM image of the range is sparse
(`sdk/mesa/device.c`, `cm_driver.agp_sparse`): a 64 KiB granule is backed at its first upload, so
Intel's larger budget costs nothing until textures use it.

The 3D planes start at the first page above everything the 2D owner uses (`i740_port_offscreen_end`:
the scanout, the DDX's cursor and overlay area, every framebuffer-manager allocation), so the
session never overlaps the DDX's own video memory.

## Texture memory management (round 5)

Lead decision 2026-11-28 round 5 item 4: a texture that cannot be committed is handled as Intel's
driver handles it, not by the software path. `gfxdd32.dll` has no eviction: its AGP allocator
(object at D:B0117570, 4 MiB chunks, 4 KiB pages) walks its heaps (D:B0109DF0), asks GFX.vxd for a
new chunk (D:B00BD580) and returns 0 when that fails; `__glDrvAgpAlloc` (D:B01078F0) passes the 0
on, and `__glDrvAgpFree` (D:B0107990) frees at once. The policy is in the raster layer
`gfxgldev.dll` (addresses **R:addr**, image base 0x10000000):

- Every texture record is in one process-wide list (head R:1001C2A0, lock R:1001C2A4 with
  `InterlockedExchange`), kept in ascending GL texture priority (the float at +0x2C); a new record
  goes after every record of a lower or equal priority (R:10009EF0..10009FD4), and a priority
  change removes and reinserts the record the same way (R:1000AA60..1000AB8F). Nothing reorders
  the list on use: it is not an LRU list.
- `glTexImage` places a level with mode 1 (R:10008407): AGP memory if the allocation succeeds, else
  system memory at once (`GlobalAlloc`, R:1000A3EE..1000A442), no eviction.
- Before a primitive the bound texture is made resident (R:10008CB8 -> R:1000A8C0): each level not
  in AGP memory is allocated with mode 0 (R:1000A300), page-rounded (R:1000A3B7..1000A3BD; a level
  below a page leaves the rest of the page to the next level of the same texture,
  R:1000A4A4..1000A4D1), and its system copy written there. On failure in mode 0 the list is walked
  from its head, skipping the texture being loaded and records with no resident level
  (`~flags & 0x7FF`, R:1000A447..1000A465); each such record is evicted whole (R:1000A6C0, levels
  -1) and the allocation retried (R:1000A48A). Evicting copies the AGP texels back to system memory
  (R:1000A726..1000A7EC), waits for the hardware when the texture may still be read by queued
  commands (the context's referenced-texture list or a fence older than the texture's,
  R:1000A81C..1000A873 -> R:10007C70: flush and wait), and frees the AGP memory (R:1000A640).
  With the list exhausted the driver flushes and waits (R:1000A4EB -> R:10007C70) and retries once
  (R:1000A500); if that fails the level stays in system memory and the context gets fallback bit
  0x100 (R:10008CC4..10008CCE), which the triangle-function choice refuses (R:10006820..10006853),
  so the primitive is drawn in software.

CiukiOS (`sdk/mesa-historical/i740/i740_context.c` `make_resident`, CiukiOS addition listed in
PATCHES.md): one texture manager per device (the contexts of one `cm_device` share it, as the
process shares Intel's list), page-rounded first-fit blocks over the session's range, the same
victim order (lowest `gl_texture_object.Priority`, then the oldest record; Mesa's
`PrioritizeTexture` and `TexParameter(GL_TEXTURE_PRIORITY)` hooks renumber the record as Intel's
reposition does), a victim still referenced by a context's unsubmitted stream makes that stream go
first (the kernel executes and idles each stream before returning), and with nothing to evict one
flush and idle and one more attempt, then the software fallback. Differences forced by the
platform, not by choice: Mesa keeps every texel image in its own memory, so nothing is copied
back; the kernel commits the range in 1 MiB pieces at their first write and keeps them until the
session closes, so evicting frees range space but no agpgart memory. An upload that the kernel
(agpgart out of memory) or the device (process out of memory for its RAM image) cannot back
returns -ENOMEM; the retries of that validation then use only pages an earlier upload reached
(backed already on both sides) and evict as above; the next validation tries a new allocation
again, as Intel's allocator asks the GART for every allocation. `glAreTexturesResident` reports
the manager's state. Host evidence: `tests/host/i740_mesa_probe.c` (eviction order, priorities,
the pending-stream flush, -ENOMEM into written pages, software only when nothing helps) and
`tests/host/i740_platform_test.c` (the kernel's -ENOMEM with agpgart refusing every allocation).

## Rasterisation and texture LOD (round 5)

From Intel's Direct3D HAL in `gfxdd32.dll`, whose render-state dispatch is a byte table at
D:B00C284C over the jump table D:B00C2740 (index: render state - 1):

- **Primitive capabilities** (D3DPRIMCAPS for lines D:B0115ACC and triangles D:B0115B04):
  RasterCaps 0x6FA9 (DITHER, PAT, SUBPIXEL, FOGVERTEX, FOGTABLE, STIPPLE, ANTIALIASSORTDEPENDENT,
  ANTIALIASSORTINDEPENDENT, MIPMAPLODBIAS, ZBIAS), ShadeCaps 0xC528A (colour flat/Gouraud RGB,
  specular flat/Gouraud RGB, alpha flat/Gouraud blend, fog flat/Gouraud), TextureCaps 0xF
  (PERSPECTIVE, POW2, ALPHA, TRANSPARENCY), TextureFilterCaps 0x0303033F (nearest, linear, both
  mip filters and both blends, DX6 MIN/MIP/MAG point and linear), TextureAddressCaps 0x17 (WRAP,
  MIRROR, CLAMP, INDEPENDENTUV), triangle MiscCaps 0x72 (MASKZ, cull none/CW/CCW), stipple 32x32.
- **Pixel centres and fill rule.** The HAL holds no 0.5 or 1/256 constant (neither single nor
  double precision; the only 0.5 constants of the package are the raster layer's colour rounding,
  e.g. R:100019F8), so Direct3D vertices reach the chip as the application wrote them: the chip
  rasterises with the Direct3D convention of its era, pixel centres at integer coordinates and the
  top-left fill rule (Microsoft, "Rasterization Rules (Direct3D 9)",
  https://learn.microsoft.com/en-us/windows/win32/direct3d9/rasterization-rules, the rules DirectX
  5-7 share), with subpixel precision in both axes (SUBPIXEL, not SUBPIXELX). That is also why the
  OpenGL layer subtracts 1/256 from y after its y flip: OpenGL's bottom-left-inclusive edges become
  the chip's top-left ones. The host chip model (`tests/host/i740_3d_model.h`) uses this rule.
- **LOD bias.** D3DRENDERSTATE_MIPMAPLODBIAS (46) is handled at D:B00BFA6A: register 13 :=
  `clamp(ftol((bias - 1.0) * 16.0), -64, 63) & 0xFFFF` (the constant 16.0 at D:B00B1118). Register
  13 is therefore a signed bias in 1/16 level, of which the chip uses 7 bits (the OpenGL layer's
  0x70 and 0x78 and the HAL's 0xFFF0 for the same -16 agree in bits 6:0), and -16 is Direct3D's
  bias 0. Intel's OpenGL layer writes -16 for linear mip filters and -8, half a level up, for
  nearest ones, which makes the chip's level truncation pick the nearest level as OpenGL 1.1
  section 3.8.1 requires. The host model selects `floor(lod + (r + 16) / 16)` (r the 7-bit value),
  blends two levels with mip mode 0 (register 0A), applies the minification filter above LOD 0 and
  the magnification filter at or below it. Round 6: the renderer wires the whole range (below)
  and the verifier admits it.
- **Specular.** D3DRENDERSTATE_SPECULARENABLE (29) writes register 08 (D:B00BF434), FOGENABLE (28)
  register 07 (D:B00BF3DE, the fog register of the captures, which confirms the reading). The
  renderer sets register 08 for OpenGL's colour sum (separate specular colour) and sends the
  secondary colour in the vertex specular RGB, where it fell back to software before; the verifier
  admits 0 and 1.

## Extensions, paletted textures and the LOD bias range (round 6)

Lead decisions of 2026-11-28 20:55: export what Intel's ICD exports, and the extensions the
renderer implements on the chip; wire the HAL's LOD bias range.

- **Extension string.** Intel's ICD (`gfxglicd.dll` PV4.0, "1.1.0 - 2805") exports GL_EXT_abgr,
  GL_EXT_bgra, GL_EXT_packed_pixels, GL_EXT_paletted_texture, GL_SGI_compiled_vertex_array,
  GL_SGI_cull_vertex, GL_EXT_compiled_vertex_array, GL_EXT_cull_vertex, GL_WIN_swap_hint (its
  extension string, read from the DLL). The Mesa 6.5.3 core already exports the first three and
  GL_EXT_compiled_vertex_array by default (`main/extensions.c`); the renderer now also enables
  GL_EXT_paletted_texture, and, as Mesa's classic drivers export what they implement,
  GL_EXT_secondary_color (the colour sum on register 08, round 5), GL_EXT_fog_coord (tnl's vertex
  fog factor in the specular alpha, the fog register 07 path) and GL_EXT_texture_lod_bias
  (register 13; WineD3D's D3DPRASTERCAPS_MIPMAPLODBIAS, which Intel's HAL reports in RasterCaps
  0x6FA9). GL_EXT_shared_texture_palette is not exported (Intel's ICD has none; the palette is per
  texture). Not exported: GL_SGI_cull_vertex / GL_EXT_cull_vertex (no implementation in the Mesa
  6.5.3 core) and GL_WIN_swap_hint (a WGL-level hint opengl32 does not forward).
- **Paletted textures** (captures `pal:<palette format>:<texture format>:<entries>[:<second>]` of
  the capture harness, `tests/host/i740_vendor/capture.c`, run 2026-11-29 on the PV4.0 DLLs whose
  hashes are listed above; glColorTableEXT reached through `DrvGetProcAddress`):
  - an RGB palette (`pal:0x1907:0x80e5:4`) is sent as RGB 5-6-5 entries with texture format 028B
    (entry 1 = (16, 247, 4) -> 0x17A0, each component truncated to its width); an RGBA palette
    (`pal:0x1908:0x80e5:256`) as ARGB 4-4-4-4 entries with format 0293 (entry 1 = (16, 247, 4, 47)
    -> 0x21F0);
  - the bulk load carries as many entries as the table has (4, 16, 256) and precedes every texture
    record (`40010004 00000000 <entries>` then `20800003 ...`); a palette changed between two draws
    of the same texture (`pal:0x1907:0x80e5:4:4`) is sent again with no texel upload;
  - a COLOR_INDEX4_EXT texture (`pal:0x1907:0x80e4:16`, `pal:0x1908:0x80e4:16`) is stored as 8-bit
    indices (texels `00 01 02 ... 07` per 8-byte strip row) with format 028B / 0293: Intel's GL
    layer does not use the 4-bit format 0312 for it;
  - Intel's driver mishandles two base formats: a LUMINANCE table (`pal:0x1909:0x80e5:4`) is sent as
    the raw luminance bytes in 5-6-5 entries (0x0000, 0x0010, 0x0020, 0x0030: blue levels instead of
    grey), an ALPHA table (`pal:0x1906:0x80e5:4`) as raw IEEE floats (0x3D808081 ...). CiukiOS
    expands every base format as OpenGL 1.1 table 3.15 defines its texture components (L to
    R = G = B, I to all four, an ALPHA table's colour white) before the same 5-6-5 / 4-4-4-4
    conversion;
  - an internal format of plain GL_COLOR_INDEX (`pal:0x1908:0x1900:16`) leaves texturing off in
    Intel's driver; Mesa 6.5.3 accepts it when the extension is on (`_mesa_base_tex_format`), and
    CiukiOS stores it as the 8-bit case.
  The four `pal:` scenes are in `tests/host/test_i740_3d.py`'s vendor-stream list: every captured
  stream passes the kernel verifier.
- **LOD bias range.** `i740_lod_bias(base, bias)` (`sdk/mesa-historical/i740/i740_hw.h`):
  `clamp(trunc(base + 16 bias), -64, 63)`, `base` the GL layer's -16 (linear mip) or -8 (none or
  nearest mip), `bias` the sum of GL_EXT_texture_lod_bias's texture-unit bias and OpenGL 1.4's
  per-object GL_TEXTURE_LOD_BIAS; for the linear base this is exactly the HAL's
  `ftol(16 (bias - 1))` (truncation toward zero of the whole value; `-15.52` gives `-15`).
  GL_MAX_TEXTURE_LOD_BIAS_EXT is 4.0 (Mesa clamps the sum to it; the register clamps at -4/+3.94
  levels). The renderer sends the 7-bit form; the verifier admits 0x0000..0x007F and the HAL's
  sign-extended 0xFFC0..0xFFFF, of which the chip uses bits 6:0.
- **Buffer objects (round 7).** GL_ARB_vertex_buffer_object is exported: Mesa 6.5.3's core
  buffer objects in client memory, as the release's savage, mga and i915 drivers export them.
  Intel's 1999 ICD has no such extension (GL 1.1); WineD3D 9, the Direct3D path the lead chose for
  this family, binds buffer objects unconditionally (`dlls/wined3d/texture.c`
  `wined3d_texture_gl_allocate_mutable_storage`), so without them it cannot upload a texture. No
  command word or chip state changes: vertex arrays reach the same TNL pipeline. Pixel buffer
  objects stay unexported. The host evidence is Wine's Direct3D 7/8/9 over the module
  (`tests/host/win32/d3d9`, `--driver i740`, `docs/design/gpu-historical-ports.md` round 23).

## Windowed session (fx-i740win)

Directive `fx-i740win` (fx-gpuhist round 24's window-present contract, `docs/design/gpu-historical-ports.md`
"Round 24", applied to the i740). A window drawable's client (`drm.c` `window_open`, the drawable's
size) gets a **windowed session**; a lease keeps the session above (its front plane is the scanout).

- **Planes** (`i740_3d_owner.c` `i740_3d_plan_window`). Front, back and depth are private planes of
  the window's size, page aligned after the scanout and the DDX's reservation
  (`i740_port_offscreen_end`), with the qword-aligned pitch of a linear surface,
  `(width * 2 + 7) & ~7`. Source: Intel's ICD renders a window into its own offscreen surfaces: in every
  capture the colour and Z records name the window-sized "back" and "zbuffer" DirectDraw surfaces the
  ICD created (C:size_64x64, 100x50, 32x200; the CiukiOS verifier checks them against such a binding,
  `tests/host/test_i740_3d.py` `test_vendor_streams_pass_the_verifier`), and its swap is a DirectDraw blit
  from that surface to the primary (C:swap). The captured colour records carry pitches of the window's
  width plus four pixels (136, 208 and 72 bytes for 64, 100 and 32 pixels): the ICD's sub-qword phase
  compensation (D:100030A7), which CiukiOS does not need because the 2D engine copies at any byte
  offset (XFree86 `I740SubsequentScreenToScreenCopy` computes `BR06`/`BR07` as `y * pitch + x * cpp`
  for every x). Heights above 1024 are refused: `info` bits 16:9 hold `ceil(height / 4) - 1` in 8
  bits, so a taller buffer would carry into the pitch field (bit 17).
  Each allocation reserves `pitch * ((height + 3) & ~3)` bytes before the next page-aligned plane,
  matching that encoded four-row granularity. Metadata, transfers, vertices and present boxes keep
  the logical window height; the extra physical rows cannot be presented. Reserving only `pitch * height`
  would let an encoded final partial group overlap the next plane (for example 320x241 at pitch 640)
  or pass the end of local memory. Planner boundary and production-owner tests cover this case.
- **Client streams.** The verifier's binding is the session's planes, so every colour record, Z
  record, fill, copy and vertex of the client stays inside the window's private planes; the screen
  (or any offset outside the planes) is refused as before, as is any vertex beyond the window's size
  plus one pixel. The client's swap packet copies its back plane into its private front; CPU
  transfers (`CIUKI_DRM_READ`/`UPLOAD`) of FRONT are the private front. `PRESENT` and
  `PRESENT_PLANE` (the lease's) are refused.
- **The window present** (`CIUKI_DRM_PRESENT_WINDOW`; `i740_3d_drm.c` `window_present`,
  `owner.c` `i740_3d_present_window`, `i740_3d_owner.c` `i740_3d_owner_present_window`). The
  shared admission (`drm_window_boxes_check`), then, inside the presenter section, one 2D copy
  packet per visible box, built by the kernel (`i740_3d_window_blits`) exactly as
  xf86-video-i740 1.3.6 (tag `xf86-video-i740-1.3.6`, commit `4ec050e2c080c5b8f24b4a11912489aa515c3b27`,
  vendored in `third_party/xf86-video-i740-1.3.6`) programs a screen-to-screen copy:
  `src/i740_accel.c` `I740SetupForScreenToScreenCopy` with `xdir = ydir = 1` and `GXcopy`
  (`BR04 = SRC_IS_IN_COLOR | SRC_USE_SRC_ADDR | BLT_LEFT_TO_RIGHT | BLT_TOP_TO_BOT | 0xCC`, `BR01 = 0`)
  and `I740SubsequentScreenToScreenCopy`'s twelve dwords `0x6000000A, BR00, BR01, 0, 0, BR04, 0,
  BR06 (source), BR07 (destination), 0, 0, h << 16 | w * cpp`. `BR00` is `src/i740_reg.h`
  `SRC_DST_PITCH`: `DST_PITCH` in bits 28:16 (the screen's pitch) and `SRC_PITCH` in bits 12:0 (the
  plane's; the XFree86 driver writes `displayWidth * cpp` into both because it copies inside the
  screen); `BR08` is `BLT_DST_H_W` (13-bit height and byte width). The source is the box minus the
  window's origin in the named plane (FRONT: the last completed frame, also the desktop's exposure
  repaint; BACK); the plane never overlaps the scanout, so the top-down left-to-right direction is
  always the right one. The packets travel as client 3 of the 3D stream between flushes, the way
  Intel's driver sends its 2D packets (section "2D packet in the 3D stream"), and run from the
  kernel's batch buffers up to the fence and the idle proof (section "Execution in CiukiOS"). Before
  execution `i740_3d_verify_window` decodes every field of every packet against the boxes (one packet
  per box, destination the box on the screen, source the same rectangle of the front or back plane
  moved by the origin, no other bit set; the screen inside local memory and disjoint from the
  planes). No box is the idle proof alone. A refusal reaches no hardware; a stall or a failed idle
  proof quarantines the session as a stream does, and the frontend ends the device for the boot.
- **The desktop.** Every request of the session ends with its fence and the idle proof, the DDX's 2D
  packets load every `BR` register they use, and the verifier assumes nothing of the 2D engine
  between streams, so the desktop's 2D operations and CPU drawing do not end a windowed session
  (`owner.c` `gl3d_yield_2d`, `gl3d_cpu_ready`), as with the Riva 128 and ViRGE windowed sessions; the
  owner's stop (a mode change, DOS full screen, shutdown) still ends it. No clip authority is needed
  (`render3d_backend.drm_window_clip` stays absent): no client request can name the screen.
- **Client.** `ciukigl-i740.dll` reports `cm_driver.window_present` (`i740_dri.c`), and opengl32
  lists family 19 among the families whose hardware renders a window at the 16-bit desktop's own
  format (`module.c` `gl_module_window16`): the i740's 3D session runs only on an R5G6B5 desktop
  (`owner.c` `gl3d_scanout`) and its planes are R5G6B5, so no frame is converted. A QUERY of a size
  other than the screen's plans the windowed session (the metadata opengl32 asks for a window
  drawable before its OPEN).

Host evidence: `tests/host/i740_3d_test.c` (planner, packets, every screen pixel on the chip model,
checker refusals, the owner's present, an 878-mutant sweep with none accepted),
`tests/host/i740_window_present_test.c` (`tests/host/test_gpuhist_window_present.py i740`: the
production owner on the XFree86 DDX register model, the real frontend and `drm.c`),
`tests/host/test_i740_3d.py` `I740WindowWgl` (the production opengl32 over the real module host
build and the real frontend), `tests/host/test_presenter_display.py`
`test_window_present_families`. Exact-chip item 9 below.

Continuation review (2026-12-02): the zero-box present checks the idle proof after the session has
touched the engine and quarantines on failure; an untouched session owes no engine proof. A regression
covers the failed proof without a FIFO kick. Attachment qualifies the minimum private window layout;
the independent screen check bounds width by half the 13-bit byte-pitch field before multiplying by
two, so a forged unsigned width cannot wrap that geometry check (covered by a regression).
Window OPEN does not first require a full-screen lease layout. A QUERY falls back to the requested
window layout when the lease reports `ENOSPC`. The production-owner fixture at 1024x768 with 4 MiB
checks this case: three screen planes do not fit, but the 320x240 window's planes and its clipped
present do, with every screen pixel checked. The WGL fixture builds the module with ASan/UBSan and
checks a single-buffered window's front-plane `glFlush` as well as double-buffered swaps.

Source cross-check: [xf86-video-i740 1.3.6 `i740_accel.c`](https://cgit.freedesktop.org/xorg/driver/xf86-video-i740/tree/src/i740_accel.c?h=xf86-video-i740-1.3.6)
lines 251–318 and [`i740_reg.h`](https://cgit.freedesktop.org/xorg/driver/xf86-video-i740/tree/src/i740_reg.h?h=xf86-video-i740-1.3.6)
lines 258–308 in the authenticated vendored tag above define the packet and its separate pitch fields.
The live source endpoints were unavailable during this continuation; the host inventory verifies the
vendored file hashes and tag. Intel's [290618-002 datasheet](https://www.vgamuseum.info/images/doc/intel/i740.pdf)
was readable online: sections 3 and 4.1 describe the shared 3D/2D command transport without encoding it,
and section 4.4.1 describes colour BitBLTs in framebuffer memory. It supplies the architectural check;
the actual packet words come from the upstream source and the already documented PV4.0 grammar.
The read-only Windows 98 Resource Kit, chapter 12 (`wrkc12_1.htm`, DirectX), likewise describes offscreen
DirectDraw bitmaps and accelerated blits; it supplies no i740 register sequence.

## Exact-chip items

1. The kernel's batch chain in contiguous system pages runs and stores its fence as the vendor's
   does: whether the i740's batch fetch and its fence store are snooped by the host bridge (CiukiOS
   writes the caches back before the kick and before each fence read), and AGP 2x with sideband
   addressing as VGARTD programs it (round 4; a board or bridge that misbehaves at 2x takes
   `display3d.cfg` `agp_rate=1x`, VGARTD's `Force1XRate`, since round 5).
2. PCI i740 boards (8086:00d1): the address window of the on-card texture memory behind the board's
   own PCI-to-AGP bridge, and how that bridge is set up. No public document describes it and
   agpgart has no driver for it; such sessions run without a texture range (accepted by the lead on
   2026-11-28, round 4, as a limit of the available sources). Only the board vendor's driver or
   documentation (e.g. Real3D's StarFighter PCI driver) could settle it.
3. Meanings of registers 01, 02, 0B, 0C, 14, 17, 1B..1F, 20..26 (emitted at their defaults; round 5
   identified 08 as specular enable and 13 as the LOD bias).
4. Alpha reference low three bits; colour-buffer `info` bit 26; texture `format` bit 8.
5. Behaviour on a malformed instruction (`INST_PARSER_ERROR` in IIR) and how to recover.
6. Bulk palette entry width beyond the 16-bit values seen.
7. The chip's own LOD estimate (which derivative measure, its precision) and its interpolation
   precision; the host model uses the Direct3D convention above.
8. Round 6: the LOD bias values other than 0x70/0x78 (Intel's GL layer sends only those; the HAL
   sends the sign-extended 16-bit form) and the 8-bit index formats 028B/0293 with a palette of
   fewer than 256 entries (the indices beyond the table are never sampled by the renderer's
   textures; what the chip reads there is not documented).
9. fx-i740win: the window present's 2D copy with different source and destination pitches in
   `BR00` (the XFree86 driver only ever writes equal ones) and a source and destination of
   different qword phase (the XFree86 driver copies at any phase inside the screen; Intel's ICD
   allocates its back surface four pixels wider, D:100030A7). Both follow `i740_reg.h`'s field
   definitions; no board has run them.
