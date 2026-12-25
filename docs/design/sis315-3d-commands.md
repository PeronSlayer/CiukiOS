# SiS 315/330 3D command grammar (CiukiOS interoperability specification)

Status: derived 2026-11-28 (fx-sis315 round 2) under the owner decision of 2026-11-28 10:43 (option 1);
extended 2026-11-29 (round 3) with the features the ICD drives on the chip: fog, stencil, culling, mipmaps,
two texture units, all texture environments, the upload formats, 32-bit depth, the 3D clear and clipping;
round 4 (2026-11-29, lead decisions 1-2) adds the ICD's 24/8 depth-layout switch and the vendor's texture
pitch rule (Sections 6.2, 6.4, 7.2); round 5 (2026-11-29, lead decisions 1-2) the ICD's 0x8B0C shadow and its
dependency on the GL call order, the words of its 3D clears, and what it emits around the layout switch
(Sections 6.2, 7.2); round 7 (2026-11-29, lead decisions) the ICD's hardware `glBitmap` (Section 7.3), the
clip words of its 3D clear (7.2) and the other calls that validate its state (`glReadPixels`, `glRasterPos`,
`glWindowPos`, 6.2); round 8 (2026-11-29, lead decisions) the ICD's vertex colour packer (Section 7.4) and
`glRasterPos` in `GL_FEEDBACK` (6.2); round 9 (2026-11-29, lead decisions) the chip's transform-and-lighting
engine as the ICD programs it (Section 5.1), the largest vertex packet (Section 4) and colours clamped to [0, 1]
before the packer (7.4); round 11 (2026-11-29, lead decision R10-2) where the ICD closes its vertex packet and
ends its colour-material batch (Section 4, "Packet boundaries"); round 12 (2026-11-29, lead decisions R11-1 to
R11-3) how full the ICD fills a packet (Section 4, "Packet capacity"), the copy-texture, pixel and colour-matrix
calls at the packet boundaries, and the extensions it advertises that Mesa 6.5.3 lacks (Section 9.1); round 13
(2026-11-29, lead decisions R12-1, R12-2) the state block the ICD sends before a clear (Section 7.1) and the
light-slot words of its unlit blocks (Section 5.1). This document is the only place where the 3D command grammar of the SiS 315 family is written down in the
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
- **[V:address]** static disassembly of the A0400 display driver `sisgrv.dll` (6.14.10.3652, image base
  0x00010000), round 4 only.
- **[X:file:line]** a public open-source file in the tree (the X.Org `xf86-video-sis-0.12.0` DDX).

Round 3 captures are tagged **[C:scene/mark]**: the scene of the harness and the marker the harness
writes before each GL call sequence. They are regenerated from the owner's pack by
`tests/host/test_sis315_vendor.py` (which also pins the facts below that carry a scene/mark tag) into the
ignored `build/sis315-vendor/run`; chip type 7 gives class 0x400, 16 class 0x800, pixel formats 2, 6 and 10
are the ICD's 16-bit, 24/8 and 32-bit depth formats.

The analysed binaries come from the owner-supplied driver pack (ignored by git, never committed or
redistributed): `third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)/Driver/D/`.

| Folder | File | Version | SHA-256 |
| --- | --- | --- | --- |
| A0400 | `sisgl.dll` (ICD, internal name OGLDRV.dll) | 6.14.10.3652 (INF `DriverVer=01/25/2005`) | `2480ce94628389c6a484e81dd025b5f87326e5e07ef6eb7ac0a21be55b32fe15` |
| A1600 | `sisgl.dll` | 6.14.10.3611 (INF `DriverVer=08/05/2004`) | `d97dbe9486962a1a1ddbf35d80537e7e9bb262e800202f5dfc19e2985a2a99d4` |
| A0400 | `sisgr.inf` | | `ea2321eca054695fc59c97985192425fd61aed3eba397461b365dc951e5fec6a` |
| A0400 | `sisgrv.dll` (display driver) | 6.14.10.3652 | `a887da1d51653b79545666a64474e9076be48fa57e721a01c2aa8e5ac0186904` |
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
| 6-7 | s, t, texture unit 1 | `0xFF` | class 0x400 `0xBA986210`, class 0x800 `0xDC986210` | `0x00800000` (8 words) |

0x8AAC is the component-enable mask and 0x8AB0 the component-format word [C:multitex/mt_modulate, both
classes for the eight-word layout]. Primitives are independent lists: a quad was sent as two triangles (six
vertices) [C:tex]. 0x8ADC is `0` for object coordinates and `1` for lit vertices (Section 5.1: position, normal, the colour with
colour material, then the units' coordinates, in layouts of six to eleven words, 0x8AB4 holding the components
after the eighth). The ICD's 3D clear (Section 7.2) sends window
coordinates instead: 0x8ADC = `0x48`, x and y in pixels (origin top-left), z the depth value itself and a
zero colour word, as a pre-transformed six-vertex quad with 0x8AE8 = `0x300000A8` (class 0x400) or
`0x30000428` (class 0x800) [C:stencil/s_clear_zs, both classes].

Packet size (round 9, lead decision 3; round 12, lead decision R11-3). The ICD fills a packet up to its vertex
block, by the rule of "Packet capacity" below: the largest packet of zbig and zbig2 is 32868 words, 2988
eleven-word lit vertices (class 0x400 [C:zbig/b_lit_cm_tex2_11, zbig2/g_l8_p0]), the largest of round 12's zcap
33792 words [C:zcap/c8_apre], and the rule allows up to the 32768-word block plus one chunk of 144 eleven-word
triangles (4752 words). The verifier admits packets of up to that bound (`SIS315_3D_MAX_PACKET` 37520, one copied
stream `SIS315_3D_MAX_WORDS` 40960 words) with the bounds and ownership checks unchanged; CiukiOS fills its packets
by the same rule (`SIS315_MAX_PACKET_WORDS`, render record `SIS315_RENDER_WORDS` 40960 words, staging for 9380
vertices).

Register 0x8AE8 selects primitive and shading [C:lines, blends]:

| 0x8AE8 | Class 0x400 | Class 0x800 |
| --- | --- | --- |
| triangle list, smooth | `0x41B06088` | `0x41B02008` |
| triangle list, flat | `0x31B06088` | `0x31B02008` |
| line list | `0x41B060A4` | `0x41B02024` |
| point list | `0x11B060A0` | `0x11B02020` |

Bits [30:28] are the shading/primitive mode (4 smooth, 3 flat, 1 point) and the low byte the primitive
type; both classes differ only in bits [15:8]. Bit 31 selects the culled orientation when culling is
enabled (0x8B00 bit 11, Section 6.1): clear for `glCullFace(GL_BACK)` with `glFrontFace(GL_CCW)` and for
`GL_FRONT` with `GL_CW`, set for `GL_FRONT`/`GL_CCW` and `GL_BACK`/`GL_CW` [C:cull/c_back, c_front,
c_cw_back, c_cw_front, both classes]. With `GL_FRONT_AND_BACK` the ICD sends no vertex packet at all
[C:cull/c_both]; CiukiOS draws no triangle either.

### Packet boundaries (round 11)

The ICD keeps one vertex packet open across draws and GL calls and closes it only at the points below
[C:zpkt, zpku, zpkc, zpka, zpkv, zpkx, zpkb, both classes; `test_sis315_vendor.py` `test_packet_boundaries`].
Each probe draws a triangle, makes the call (changed and restored with the same entry point, or once with the
value in force), draws a second triangle in the same state and ends with `glFinish`; one vertex packet means the
call kept the packet open.

Two draws share one packet when the records before the packet (the state block, 0x8AE8, the layout words and the
flush) are word for word equal and no closing call came between them:
- separate draws merge: consecutive `glBegin`/`glEnd` pairs (forty in one packet), `glDrawArrays` and
  `glDrawElements` twice, `glMultiDrawArraysEXT`, arrays then immediate primitives and back, display lists before,
  after and between immediate primitives, a `glColor`, `glNormal` or `glTexCoord` between primitives, an empty or
  incomplete `glBegin`/`glEnd`, an invalid enum [C:zpkt/l_s0, l_s3-l_s9, l_s12-l_s18, l_s20-l_s29];
- triangles, quads, strips, fans and polygons are one chip primitive, so they merge; lines after triangles (or
  points, or triangles after lines) start a new packet (0x8AE8 differs) [C:l_s1, l_s2, l_s10, l_s11, l_s19];
- a call that changes a state and restores it before the next draw leaves the packet open unless it is listed
  below (for example `glAlphaFunc`, `glBlendFunc`, `glDepthFunc`, `glEnable`/`glDisable(GL_BLEND)`, `glCullFace`,
  `glFrontFace`, `glScissor`, texture parameters, fog) [C:zpkt/l_p104, l_p105, l_p109; zpkc/k1-k3, k11-k13].

Calls that close the packet, both classes:
- every call of `glLoadIdentity`, `glLoadMatrix*`, `glMultMatrix*`, `glRotate*`, `glScale*`, `glTranslate*`,
  `glFrustum`, `glOrtho`, `glPopMatrix` and `glLoad/MultTransposeMatrix*ARB` while the matrix mode is
  `GL_MODELVIEW` or `GL_PROJECTION`, the value in force included (a texture matrix and `glPushMatrix` alone do not)
  [C:l_c29, l_p124-l_p129, l_p131, l_p132, l_r5-l_r13, l_r32, l_r33, l_p130, l_r14];
- every `glDepthRange` and every `glPolygonStipple` [C:l_p122, l_r15, l_p45, l_r23, l_q26];
- `glViewport`, `glPolygonOffset`, `glMaterialf` and `glMaterialfv` when the value changes; `glMateriali` and
  `glMaterialiv` at every call [C:l_s30, l_q16, l_p133, l_r16, l_c14-l_c17, l_p31, l_p32, l_r0-l_r4];
- `glEnable`/`glDisable` of `GL_SCISSOR_TEST` at every call, of the three polygon offset modes and of
  `GL_TEXTURE_GEN_S`/`T` when the state changes (not `GL_TEXTURE_GEN_R`/`Q`), `glEnable(GL_COLOR_MATERIAL)` at every
  call [C:l_p3, l_r20, l_p11-l_p13, l_r17-l_r19, l_p15, l_p25, l_p26, l_r21, l_r22, zpkc/k20];
- `glPopAttrib` of a group holding `GL_POLYGON_BIT`, `GL_LIGHTING_BIT`, `GL_VIEWPORT_BIT`, `GL_ENABLE_BIT` or
  `GL_SCISSOR_BIT` [C:l_c28, l_p86, l_p92, l_p94, l_p100, l_r24-l_r27, l_r35, zpkc/k34-k37];
- `glClear`, `glBitmap`, `glReadPixels`, `glDrawPixels`, `glCopyPixels`, `glCopyTexSubImage2D` (also when it fails
  for want of a texture image), every `glAccum` operation (with the accumulation buffer every ICD pixel format has),
  `glFlush`, `glFinish` [C:l_p156, l_p118, l_p158, l_p159, l_p66, l_p80-l_p82, zpkc/k30, zpka/a_pk0-a_pk6];
- round 12: `glCopyTexImage1D`, `glCopyTexImage2D`, `glCopyTexSubImage1D` and `glCopyTexSubImage3DEXT` at every
  call, also one that fails (level -1, a wrong target) [C:zpkm/m_pk0-m_pk5].

Round 12, not closing on either class and not validating [C:zpkm/m_pk6-m_pk11, m_probe6-m_probe11]: the pixel
calls in error cases (`glDrawPixels` with an invalid format or a negative width, `glReadPixels` with an invalid
type, `glCopyPixels` with an invalid type: `GL_INVALID_ENUM`/`GL_INVALID_VALUE`, as the harness read them) and
`glDrawPixels`/`glCopyPixels` at an invalid raster position. `glBitmap` at an invalid raster position validates and
draws its quad (round 8: the quad is not copied) [C:m_probe12, m_pk12]. The ICD has no `GL_ARB_imaging`:
`glMatrixMode(GL_COLOR)` is `GL_INVALID_ENUM`, so the matrix calls after it act on the model-view and close the
packet as above [C:m_pk13-m_pk16]; CiukiOS keeps Mesa 6.5.3's colour matrix, which acts on no chip state and
closes nothing (report item R12-7).

Calls that close it on class 0x800 only: every call after which the ICD runs its lighting validation
(Section 5.1, the value in force included where it validates), `glEnable`/`glDisable(GL_LINE_STIPPLE)` when it
changes, every `glPointParameter*`, every `glHint(GL_POINT_SMOOTH_HINT)` and every `glEnable`/`glDisable
(GL_VERTEX_PROGRAM_POINT_SIZE_ARB)` [C:zpkt/l_c5-l_c13, l_p4-l_p10, l_p153, l_p154, l_p160, l_p196, l_q0-l_q49,
l_r21, l_r22, l_r28-l_r31].

Not closing on either class: the `GL_ARB_vertex_program` entry points with vertex programs disabled
(`glBindProgramARB`, `glProgramStringARB`, the environment and local parameters, the generic attributes and their
arrays, `glGetProgramivARB`) and, vendor only, the entry points Mesa 6.5.3 lacks: `GL_SGIS_multitexture`,
`GL_KTX_buffer_region` (`glNewBufferRegion`, `glReadBufferRegion`, `glDrawBufferRegion`), `glAddSwapHintRectWIN`,
`GL_ATI_vertex_array_object`/`GL_ATI_element_array` (`glNewObjectBufferATI`, `glArrayObjectATI`,
`glElementPointerATI`) and `GL_NV_vertex_array_range`; none of them validates either [C:zpkv, zpkx].

The colour-material batch (Section 5.1) is not the packet: a packet closed for a changed state, a matrix, a
validation, `glClear` or `glBitmap` keeps the batch's material words, and only these calls end the batch, so the
next packet takes the colour-material colour again: `glFlush`, `glFinish`, `glReadPixels`, `glDrawPixels`,
`glCopyPixels`, `glCopyTexSubImage2D`, the other copy-texture calls of round 12, `glAccum`, a `glMaterial*` call
that closes the packet, `glPopAttrib` with `GL_LIGHTING_BIT` and `glEnable(GL_COLOR_MATERIAL)` [C:zpkc/k4-k38,
zpka/a_pk0-a_pk6, zpkb/b_bitmap, zpkm/m_pk0-m_pk5].

The ICD fills a packet up to its vertex block (above). A `glBitmap` inside an open packet makes the ICD dispatch
that packet with its length word still 0, its vertices following unframed, before the bitmap block
[C:zpkb/b_bitmap, both classes]; that stream is not in the CiukiOS grammar (a record must be complete) and is not
copied: CiukiOS closes the packet with its length first (report item R11-2).

**CiukiOS** (`sdk/mesa-historical/sis315_render.c`, `sis315_emit.c` `sis315_emit_draw_state`): the staged
vertices of a context stay open across Mesa pipeline runs with the state, target and records they were staged
under; a run whose records (`sis315_emit_draw_state`, units marked fresh as already invalidated) equal them joins
the packet, any other run or record closes it first, and the calls above close it through dispatch wrappers (after
Mesa's own call: the vertices before the call are drawn first, an unchanged value making the wrapper flush vbo
itself). Round 12: the packet is filled as "Packet capacity" says. Host evidence: `tests/host/sis315_mesa_test.c` runs the shared scenes and compares every mark's digest
with the ICD's (`lit_expect`), and `check_bitmap_packets` checks zpkb's structure; four mutations of the glue
(no joining, no closing call, no class 0x800 validation close, no batch end) fail 661, 570, 294 and 30 marks.

### Packet capacity (round 12)

How full the ICD fills a packet was measured in the harness over every layout, primitive and drawing path (zcap,
63 marks, both classes; an investigation scene varied the draws' sizes and the vertices already in the packet) and
read in the code that sets the command buffer up:
- The command buffer's limit is its start plus `0x20000` bytes, 32768 words [D:0x69019CE6-0x69019CF3]; the
  registry value `GL_Vertex_Block_Size` sizes another mode's vertex buffer and changes nothing here (the harness
  set it to 0x4000, 0x10000 and 0x20000).
- Each new buffer starts with the state block (the records before the packet), then the vertex packet.
- A draw's vertices are appended in chunks: glBegin/glEnd primitives and display lists in chunks of 36 input
  vertices [D:0x6901F824, `cmp edx,0x24`]: 36 points, 18 lines, 35 segments of a line strip or loop (a loop's closing
  segment belongs to its last chunk), 12 triangles, 9 quads, 34 triangles of a strip, fan or polygon, 17 quads of a
  quad strip (a strip continues from the previous chunk's last two vertices). Vertex arrays (`glDrawArrays`,
  `glDrawElements`) in chunks of 144 vertices [D:0x690201FB-0x69020209, 0x690202A3, `0x90`] for points, lines,
  triangles and quads, of 72 for line strips and loops (71 segments), of 36 for triangle and quad strips, and for
  fans and polygons a first chunk of 144 vertices (142 triangles), then 144 new vertices each (144 triangles) when
  the draw starts a packet [C:zcap/c*_a*, c0_apre, c8_apre, c0_a2x].
- After each chunk, and at the end of each draw, the packet is closed and the buffer submitted when the write
  position is past the limit (`cmp eax,[esi+0x16158]; jbe` [D:0x6901AEC6]): a position of exactly 32768 words
  keeps the packet open [C:zcap/c8_pts, class 0x400: 274 + 11 x 2954 = 32768]. The next packet starts a new buffer
  with the state block again. Separate small draws merge (above) until the end-of-draw test closes the packet
  [C:zcap/c0_sep, c0_sepl, c0_loops, c0_asep].
- So a packet holds at most the block less the records before it plus one chunk: the measured packets are 32544 to
  33792 words (8172 four-word, 2988 eleven-word vertices from glBegin/glEnd triangles on class 0x400; class 0x800,
  whose state block is longer, 36 vertices fewer in some layouts) [C:zbig2, zcap].
- Two quad-strip triangles per quad, (v0, v1, v2) and (v2, v1, v3) [C:zcap/c0_m8, c0_a8, c8_m8].
- An incomplete primitive at a glEnd is padded with vertices from the ICD's vertex buffer (a seventh line vertex
  is sent paired with a repeated vertex; seven or eight triangle vertices are sent as nine) [investigation scene];
  GL drops incomplete primitives, and so do Mesa and CiukiOS (report item R12-4). A fan or polygon from vertex
  arrays is sent with more triangles than it has (10670 for a 10080-vertex fan), in the four-word layout different
  ones from run to run of the same program [C:zcap/c0_a6, c0_a9; `test_sis315_vendor.py` `LIT_UNSTABLE`]: not
  copied, CiukiOS sends the fan's own triangles with the chunks above (report item R12-3).

**CiukiOS** (`sdk/mesa-historical/sis315_render.c` `block_position`, `block_check`, `chunk_size`, `chunk_step`):
the open packet stays open while its position is within the block; the position is the CiukiOS stream since its
initialisation block (the ICD sets its context up once, CiukiOS at the head of each submission) plus the open
packet's records, header and staged vertices, less the records CiukiOS adds to the state block the ICD sends again
(0x8B18 without the alpha test, 0x8B5C and 0x8B60 without blending, and without texturing 0x8D30, 0x8D34,
0x8D44; CiukiOS sends the complete state, the ICD's block those only with their function on) [C:zcap, the first
block of each mark; round 13: zclb/b_alpha, b_blend, b_apts, b_bpts, b_l1, b_l2, both classes]. Round 13: the clear blocks of
Section 7.1 count as the ICD's, less the same words. Chunks are counted per GL draw (Mesa's
`_mesa_prim` begin flag; the vbo wrap fix, PATCHES.md item 68, keeps the flag of a continued primitive clear) in
the primitives CiukiOS stages, by the path (`glDrawArrays`, `glDrawElements` and `glDrawRangeElements` are marked
by wrappers of vbo's entries); a full block closes the packet, submits the stream and opens the next packet with
the same state. Host evidence: the zcap digests (`lit_expect`): 58 of 63 marks per class carry the ICD's words and
packet boundaries; c0_a6, c0_a9, c8_a6, c8_a9 (R12-3) are recorded deviations. Seven mutations of the rule fail
104, 8, 8, 6, 6, 2 and 1 marks (build/codex/sis315-report.md, Round 12). Round 13: c0_clr matches (the clear
block of Section 7.1, lead decision R12-1); the unlit blocks after lighting carry the slot words (Section 5.1,
R12-2). The round-13 scene zclb (25 marks, both classes) puts a long draw after each case (and, for the alpha and
blend words, 9000 one-point draws, whose packets end to the vertex): 22 marks carry the ICD's packets; b_mid,
b_mid2 and b_midst are recorded deviations. A second table (`cap_calls.inc` `clb_slots`) compares the light-slot
words of each mark's first block and its fill's end word with the ICD's.

**Records after a packet closes in the middle of a buffer** [C:zpkt, zpkb, zclb/b_mid, b_mid2, b_midst, both
classes]. When the ICD closes a packet and opens another in the same buffer (a closing call of "Packet
boundaries", a `glBitmap`, a `glClear` after a draw), it sends before the new packet only the registers that
changed (after a `glClear` with nothing changed, none at all: the new packet follows the fill's end sequence),
never the whole state block. CiukiOS sends its complete state block before every packet, so a long draw after such
a close fills its packet up to that block's length earlier than the ICD (report item R13-1).

## 5. Transform and viewport

The engine transforms vertices itself. Registers 0x95A0-0x95DC hold a 4x4 matrix in column-major order
(binary32) [C:tri, persp]. 0x95E0-0x960C hold the upper three rows of the model-view matrix (twelve
words, column by column) and 0x9610-0x9630 the 3x3 normal matrix: both are identity in round 2's captures,
and follow `glTranslatef` in [C:mv/mv_translate, fog2/f_mv]; the fog distance (Section 6.6) is computed from
the model-view. CiukiOS sends Mesa's model-view, and as the normal matrix the ICD's own inverse of it (Section
5.1; the cofactor matrix for a model-view whose bottom row is not 0 0 0 1, which the ICD does not invert and
whose lit batches Mesa lights). 0x9408-0x941C hold the viewport mapping, and 0x8B64/0x8B68 the clip rectangle. The ICD computes them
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
context initialisation writes `0x60000000` to 0x8B64 before any clip is known [C]. The lighting registers
0x9400, 0x9A00-0x9AAC are written by every draw (Section 5.1; unlit, the material and light-model words are
GL's, unused by an unlit vertex) [C].

Clipping. The ICD sends triangles that cross the near plane or lie partly outside the view volume as they
are, in one packet, without splitting them [C:clip/k_near and the other `k_` marks, both classes]: the
transform engine clips. CiukiOS does the same (its renderer no longer falls back to Mesa for clipped
primitives). The host model clips against the near and far planes of the 0x95A0 output and bounds x and y by
the clip rectangle; that the hardware clips this way, and that no pixel leaves 0x8B64/0x8B68 in doing so,
is exact-chip items E11 and E5.

### 5.1 Transform and lighting (round 9)

Lead decision 4 of round 9 (driver rule 2): the SiS 315 lights on the chip and `sisgl.dll` uses it; CiukiOS
programs it as the ICD does. Evidence: the shared scenes `tests/host/sis315_vendor/lit_scenes.inc` (zlit, zlit2,
zlitv, zlitcm) and, round 10, `lit_calls.inc` (zlitva, zlitcm2), run by the vendor harness and by Mesa 6.5.3 with
the CiukiOS renderer; every mark's lighting words and lit vertices are compared by digest (the table `lit_expect`,
both classes, 773 marks), and the vendor test pins the facts below [C:scene/mark]; the ICD's validation is
0x69023146 [D].

**Registers.**

| Register | Content |
| --- | --- |
| 0x8ADC | `1`: lit vertices (Section 4) |
| 0x8AE0, 0x8AAC, 0x8AB0, 0x8AB4 | the lit layout: tags 0-2 position, 3-5 normal, 6 colour (with colour material), 8-9 unit 0, a-b (class 0x400) or c-d (class 0x800) unit 1, four bits each from 0x8AB0 bit 0 into 0x8AB4; e.g. `0x00543210` (six words), `0x86543210`/`0x9` (colour and one unit), `0x86543210`/`0xBA9` or `0xDC9` (eleven words) [C:zlit/l_dir0, zlit2/m_cm_tex, m_tex2, m_cm_tex2] |
| 0x9400 | `0x20` (class 0x400) or `0`, unlit; lit adds `0x84`, `0x02` with `GL_SINGLE_COLOR`, `0x09` two-sided and `0x10` with counter-clockwise front faces [D:0x69023146-0x6902320A; C:zlit/l_dir0, l_two, l_sep] |
| 0x9A00 | bits 31:20 the material sources (pairs `10` = the material word; colour material clears bit 25 ambient, 31 and 21 diffuse, 29 and 23 specular, 27 emission; `0xAAA` without), 19:17 the fog mode (6.6), 14 colour material (unlit: set), 13 `GL_NORMALIZE`, 12 local viewer, 10 lighting, 7:0 the enabled slots; a directional light whose cutoff is in [0, 90] keeps its slot without the enable bit [D:0x69022E86-0x69022F13; C:zlit2/m_dir_cut90, zlit/l_all8] |
| 0x9A04 | two bits per slot from bit 31: 2 directional, 1 spot, 0 point; class 0x800 bits 9:0 the colour-material sources (`0x2AA` without, `0x2A2` ambient, `0xA8` diffuse, `0x22A` specular, `0x28A` emission, `0xA0` ambient and diffuse); `0xFFFFF000` at context creation [D:0x690232CF-0x69023334] |
| 0x9A10-0x9A50 | the material: diffuse, ambient, specular, emission (three floats scaled by 255, then an alpha byte), shininess; two-sided, 0x9A10 holds the clockwise faces' material and 0x9A60-0x9AA0 the counter-clockwise faces' [D:0x6902429E; C:zlit/l_two, zlit2/m_two_cw] |
| 0x9AA4-0x9AAC | the light-model ambient (red, green, blue) |
| 0x9B00 + 0x80 * slot (class 0x400) | +0/+8/+0x10 position (eye), +0x18/+0x20/+0x28 the normalised direction to a directional light or the negated normalised spot direction, +0x30-0x50 ambient, specular, diffuse (three floats each), +0x54 `0x7F7FFFFF`, +0x58-0x60 constant, linear, quadratic attenuation, +0x64 spot exponent, +0x68 cosine of the cutoff, +0x6C `0`, +0x70 `1.0` [D:0x69023420] |
| 0x9B00 + 0x60 * slot (class 0x800) | +0 position (directional: the normalised direction, also at +0xC), +0xC spot direction, +0x18-0x38 colours, +0x3C `0x7F7FFFFF`, +0x40-0x48 attenuation, +0x4C exponent, +0x50 cosine, +0x54 `0`, +0x58 `1.0`, +0x5C sqrt(FLT_MAX) [D:0x69023914] |

**Slots in unlit blocks (round 13, lead decision R12-2).** Once a lit draw has been validated, every later unlit
block (draws and the clear block of Section 7.1) still carries the slot words that lit draw sent: the slots of the
lights enabled at that validation, a dropped directional light's slot included, with the same words; `glLight*`
and `glEnable(GL_LIGHTi)` calls made while unlit change neither the slots nor their words (the unlit validation
leaves them, 0x690233F2) [C:zclb/u_l0-u_l2, u_clr, u_2l, u_chg, u_none; zlit/l_off; zlit2/m_off_after,
m_off_after_cm; zpku/u_q*; zbig/b_lines4: every unlit block after a lit one in the 438 captures]. CiukiOS keeps the
slots of its last lit draw (`sis315_render.c` `run`: `slot_light`) and sends them in unlit draw and clear blocks
(`sis315_lighting.unlit_slots`); the hardware `glBitmap` block (Section 7.3) keeps none, since the ICD sends no
whole block for a bitmap after a lit draw [C:zpkb]. The words are not in the digests (0x8ADC is 0), but their
length is in every unlit packet's position: 15 registers for a directional light, 16 for a positional one on
class 0x400 (17 on class 0x800) [C:zclb].

**Arithmetic.** The ICD computes on the x87 with its 64-bit significand and rounds where it stores a float;
CiukiOS repeats each step with `long double` and an explicit single-precision store (`sis315_emit.c`):
- the inverse of an affine model-view gives the normal-matrix words 0x9610-0x9630: 2x2 cofactors rounded, the
  determinant and its reciprocal unrounded, each element rounded once [D:0x690821EE];
- a light's eye position is the model-view applied when `glLightfv(GL_POSITION)` is called, rounded once;
- the spot direction goes through the inverse and an approximate normalisation: a reciprocal square root from
  `0x5F375A00` and Newton steps [D:0x69082038];
- the slot directions are normalised again with `fsqrt`: class 0x400 sums (xx + yy) + zz for a directional light,
  and both classes sum (xx + zz) + yy for the spot direction;
- the cutoff cosine is `cos` of cutoff * (float)(pi / 180) in double, rounded;
- material colours are v * 255 rounded and alphas `_ftol(a * 255)`; light colours, the light-model ambient and
  the emission go through the ICD's 255-scaled copies and back (two roundings).

Every value of the 64 colour marks and of the model-view marks matches [C:zlit2/m_col*, m_mv0_*, m_mv1_*, m_mv3_*].

**When the ICD validates** [C:zlitcm, 36 probes; round 10 zlitcm2, 198 probes and 50 same-value probes, and the
vendor-only zlitcap; both classes]. Its lighting words (0x9400, 0x9A00, 0x9A04 and the separate-specular bits) are
recomputed at the next draw after any call to these entry points, a call that leaves the value unchanged included:
- `glLight*` and `glLightModel*` (float, integer and vector forms);
- `glShadeModel`, `glColorMask`, `glPopAttrib` (every attribute mask), `glPopClientAttrib`;
- `glLineStipple`, `glPolygonStipple`, `glTexGen*`, `glClipPlane`;
- `glDrawBuffer`, `glReadBuffer`, `glClearAccum`, `glClearDepth`, `glClearStencil`, `glStencilMask`, `glIndexMask`,
  `glLogicOp`, `glStencilFunc`, `glStencilOp`;
- `glRenderMode`, `glBitmap` (also with a zero-size bitmap);
- `glHint` with `GL_PERSPECTIVE_CORRECTION_HINT`, `GL_GENERATE_MIPMAP_HINT_SGIS` or `GL_TEXTURE_COMPRESSION_HINT_ARB`
  and a valid mode [D:0x69100EFC-0x69100FF4]; the smoothing and fog hints set other state;
- `glViewport`, only when the viewport changes [C:zlitcm2/c2_same16];
- `glEnable`/`glDisable` of `GL_LIGHTING`, `GL_COLOR_MATERIAL`, `GL_NORMALIZE`, `GL_RESCALE_NORMAL`,
  `GL_STENCIL_TEST`, `GL_DITHER`, `GL_LINE_SMOOTH`, `GL_POINT_SMOOTH`, `GL_POLYGON_SMOOTH`, `GL_POLYGON_STIPPLE`,
  `GL_TEXTURE_GEN_S/T/R/Q`, `GL_AUTO_NORMAL`, every `GL_MAP1_*`/`GL_MAP2_*`, `GL_COLOR_LOGIC_OP`, `GL_INDEX_LOGIC_OP`,
  `GL_COLOR_SUM_EXT`, `GL_VERTEX_PROGRAM_ARB`;
- `glEnable` of `GL_LIGHTi` or `GL_CLIP_PLANEi` always, `glDisable` only of an enabled one [D:0x69103F67 (light,
  bit 0x20), 0x69103EFA-0x6910404C (clip plane, bit 0x01); C:zlitcm2/c2_same10, c2_same20, c2_same46;
  zlitcap/on_probe0, on_probe9, off_probe0, off_probe4];
- `glEnable`/`glDisable` of `GL_LINE_STIPPLE` when it changes, on class 0x400 only (bits 0x802; class 0x800 takes
  another path) [D:0x69103A37-0x69103A9F, 0x6910420C-0x69104269; C:zlitcm2/c2_probe9, c2_same44].

They stay as they were after `glMaterial*`, `glColorMaterial`, `glFrontFace`, `glCullFace`, the matrix calls (every
mode, `glDepthRange`, the transpose forms), fog, blending (`glBlendFunc`, `glBlendColorEXT`,
`glBlendEquationEXT`), the depth and alpha tests, `glLineWidth`, `glPointSize`, `glPolygonMode`, `glPolygonOffset`,
`glScissor`, the texture parameter, environment, image and object calls, the pixel transfer, store, map and zoom
calls, `glReadPixels`, `glDrawPixels`, `glCopyPixels`, `glRasterPos*`, `glWindowPos*`, the current attributes
(`glColor`, `glNormal`, `glTexCoord`, `glIndex`, `glEdgeFlag`, `glSecondaryColorEXT`, `glFogCoordEXT`,
`glMultiTexCoord`), the vertex-array and client-state calls, `glActiveTextureARB`, `glClientActiveTextureARB`,
`glPointParameter*ARB`, `glSampleCoverageARB`, the evaluator map definitions, the selection-name calls in render
mode, `glClear`, `glFlush`, `glFinish`, the queries, and `glEnable`/`glDisable` of the alpha test, blending,
culling, the depth test, fog, the scissor test, texturing (1D, 2D, 3D, cube map), polygon offset,
`GL_MULTISAMPLE` and its sample modes, and `GL_VERTEX_PROGRAM_POINT_SIZE/TWO_SIDE_ARB`. A display list replays
what it holds: compiling a trigger does not validate, executing or replaying it does [C:zlitcm2/c2_probe166-168].
The calls zlitcm2 does not cover are drawing calls (`glBegin`, vertices, `glDrawArrays`/`glDrawElements`,
`glRect*`, `glEvalMesh*`, `glEvalCoord*`, `glEvalPoint*`, `glArrayElement`), which validate when one is pending
anyway, `glAccum` without an accumulation buffer (an error), and the vendor extensions Mesa 6.5.3 does not provide
(`GL_ATI_*`, `GL_NV_vertex_array_range`, `GL_KTX_buffer_region`, the ARB vertex-program entry points).

The dirty bits 0x01 and 0x20 of context word 0x38F4 gate the validation [D:0x690973F6]; the triggers set them
directly (`or [ctx+0x38F4], 1`: `glClearDepth` 0x691004B5, `glStencilMask` 0x691022FF, `glIndexMask` 0x6910104D,
`glDrawBuffer` 0x69100885, `glLogicOp` 0x691018DA, `glStencilFunc` 0x6910238F, `glStencilOp` 0x6910247C,
`glPopClientAttrib` 0x691050B0, `glClipPlane` 0x6908C84F, `glRenderMode` 0x69087471) or through state that
leads to them (`glLineStipple`, `glPolygonStipple`, `glBitmap`: 0x802/0x804); `glColorMaterial` sets neither
[D:0x691005DE], and `glLineWidth`, `glDepthMask` and `glDepthFunc` set others (0x6, 0x80). Consequences:
- A `glColorMaterial` mode change alone keeps the sources of the earlier mode [C:zlit/l_cm_d, l_cm_a, l_cm_s,
  l_cm_e].
- The separate-specular bits (0x8B04 bit 18, class 0x800 also 0x8B00 bit 4) are set by a lit validation with
  `GL_SEPARATE_SPECULAR_COLOR` and cleared only by an unlit one [D:0x690231D1, 0x690232D7, 0x69023414, 0x690233F9;
  C:zlit/l_cm_ad].
- The rescale factor (1 / |third column of the inverse|) is recomputed only when a changed model-view that is not
  the identity is validated with `GL_RESCALE_NORMAL` on; it is 0 until then [D:0x6908C99E; C:zlit2/m_rescale_id,
  m_rescale_s2, zlit/l_rescale].
- Per-point materials between `glBegin` and `glEnd` send each point as its own draw [C:zlitv/v_lit, zvc/v_lit].

**The colour-material colour** (round 10) [C:zlitva, both classes; `test_sis315_vendor.py`
`test_colour_material_colour`]. With `GL_COLOR_MATERIAL` the lit layout carries each vertex's colour (Section 4),
and the material words carry, for the components the mode tracks, one colour per batch that the ICD keeps:
- a lighting validation takes the current colour, including a colour set between `glBegin` and `glEnd` or by a
  replayed display list [C:zlitva/v_im_after, v_li_after];
- `glColor*` outside `glBegin`/`glEnd`, immediate or replayed from a list, sets it [C:zlitva/i_nov, l_outside,
  r_c1, v_lo]; `glColorMaterial` with `GL_COLOR_MATERIAL` on takes the current colour [D:0x69100637-0x69100656;
  C:zlitcm/cm_probe0];
- colours between `glBegin` and `glEnd` (immediate, `glArrayElement` or a list) and colour arrays do not set it,
  and a colour array leaves the current colour unchanged [C:zlitva/i_next, l_after, r_plain, a_after, v_ar_after];
- a batch keeps the colour of its first `glBegin` (or of the draw, for vertex arrays): a `glColor` between two
  primitives of one batch neither ends the batch nor changes its words [C:zlitva/i_two, l_between, a_mixed];
  `glFlush` and `glFinish` end a batch [C:zlitva/i_flush]; round 11: a batch spans packets, and only the calls
  listed in Section 4 ("Packet boundaries") end it [C:zpkc];
- a component the mode stops tracking keeps that colour [C:zlit2/m_cm_tex, m_tex2, zlitcm/cm_probe0].
Vertex arrays therefore take the current colour at the draw (`glDrawArrays`, `glDrawElements`,
`glMultiDrawArraysEXT`, `glLockArraysEXT`) [C:zlitva/a_*], and display lists the colour their own `glColor` calls
outside `glBegin`/`glEnd` set, else the colour current when the list is called [C:zlitva/l_*].

**CiukiOS** (`sis315_emit.c` `sis315_light_validate`, `sis315_render.c`):
- the same words, derived from Mesa's GL state;
- the validation runs only after the calls listed above (`SIS315_TRIGGER_ENTRIES` and the wrappers of
  `glEnable`/`glDisable` (`light_cap`), `glViewport`, `glHint`, `glRenderMode`, the stencil calls, `glPopAttrib`
  and `glBitmap`): each wrapper sets the pending flag after Mesa's own call, which draws the earlier vertices first;
  a display list executes the wrappers when it runs, not when it is compiled, as the ICD;
- the colour-material colour is kept as the ICD keeps it: `glBegin`, `glColor*` and `glVertexAttrib*NV` (attribute
  3, the form Mesa's display lists replay `glColor` in) are replaced in vbo's `GLvertexformat`, `glColorMaterial` in
  the dispatch, and each batch takes one colour;
- the ICD's rescale factor and eye-space values, and per-point material draws.

A batch whose model-view is not affine or not invertible is lit by Mesa and drawn unlit. Mesa 6.5.3's
per-vertex material arrays were broken upstream, in immediate mode (all of them aliased the first material) and in
display lists (they were bound to arrays the lighting stage does not read); the build copy carries upstream's fixes
(`third_party/mesa-6.5.3-historical/PATCHES.md` items 57 and 60), so a list's materials draw as in immediate mode
[`tests/host/sis315_mesa_test.c`: the list's per-point draws equal immediate mode's; lit triangles identical].

**Recorded deviations** (rows `LIT_DEVIATES`):
- Flat shading: the ICD sends each vertex its own normal and colour; CiukiOS sends the provoking (last) vertex's for
  every vertex (lead decision 2 of round 9; the chip's provoking vertex is E17) [C:zlit/l_flat, zlitcm/cm_probe21].
- `glRotatef` about an oblique axis: its model-view words differ from Mesa's by a few ulps. Derived from the
  vendor's own model-view words, the lighting words are the vendor's (`tests/host/sis315_test.c`, round 9)
  [C:zlit2/m_mv2_*].
- A `GL_COMPILE_AND_EXECUTE` list's colour (round 10): the ICD validates its execution with the list's last vertex
  colour packed to bytes (`0x42C00001` for 0.375), also when the list is replayed later; CiukiOS takes the colour GL
  defines [C:zlitva/l_compile_execute, l_replay].
- A display list's per-vertex materials (round 10): the ICD sends the list's points as one draw with the last
  material; CiukiOS draws them as the ICD draws the same points in immediate mode, per point with each point's
  material, as GL requires (the upstream fix of PATCHES.md item 60) [C:zlitva/l_materials, i_materials].

Not copied, and left out of the digest: the ICD keeps the fog words 0x9A54-0x9A5C of other modes, 0x9A00's fog
bits after `glDisable(GL_FOG)` and 0x8B00 bit 9 after texturing, also without lighting [C:fog2/f_off,
multitex/mt_unit1_only, zbm/bm_qc, zlit/l_tex]. The verifier refuses that 0x8B00 value.

## 6. State registers

The ICD re-sends a complete state block before every primitive batch, followed by a class-specific flush
sequence, the vertex packet and an end sequence [C:tri, both classes]:

- class 0x400, before the packet: 0x8B04 = `state | 0x00208000`, 0x8B04 = `state`, eight writes 0x8B00 =
  `enable | 0x40200040`, 0x8B00 = `enable`; after the packet: four writes 0x8D60 = `2`, then the same
  flush.
- class 0x800, before the packet: 0x8B04 = `state`, four writes 0x8B00 = `enable | 0x00200040`, 0x8B00 =
  `enable`; after the packet: 0x8D60 = `3`, then the same flush.

The exact effect of these sequences is not documented; CiukiOS reproduces them word for word (exact-chip
item E3).

### 6.1 Enable and state words

| Register | Field | Meaning | Evidence |
| --- | --- | --- | --- |
| 0x8B00 | per class base | enable word: class 0x400 base `0x000000A0`, class 0x800 base `0x20210084` | [C] |
| | bit 1 | blending | [C:blends] |
| | bit 3 | fog (Section 6.6) | [C:fog2/f_linear] |
| | bit 11 | face culling (orientation in 0x8AE8 bit 31, Section 4); 0x9404 bit 3 is cleared at the same time | [C:cull/c_back] |
| | `0x1600` (bits 12, 10, 9) | texture unit 0 | [C:tex] |
| | `0x2600` (bits 13, 10, 9) | texture units 0 and 1 | [C:multitex/mt_modulate] |
| | bit 17 | alpha test | [C:blends] |
| | bit 19 | depth test | [C:zfuncs] |
| | bit 20 | depth (or stencil) write | [C:zfuncs; stencil/s0207] |
| | bit 22 | stencil test | [C:stencil/s0200..s0207] |
| | class 0x800 bits 15, 5 | flat shading (with 0x8AE8) | [C:blends] |
| 0x8B04 | per class | class 0x400 `0x02592140`, class 0x800 `0x06802040`; + bit 17 when textured, + bit 14 when a colour mask is set, + bit 11 when stencil is written but depth is not (stencil enabled, depth test or depth mask off) | [C; stencil/s_refmask `0x02592940`] |

The ICD also sets 0x8B00 bit 9 alone for `glHint(GL_FOG_HINT, GL_NICEST)` and when only texture unit 1 is
enabled, and 0x8B04 bit 5 for a texture LOD bias [C:fog2/f_nicest, multitex/mt_unit1_only, filters/lod_bias];
CiukiOS leaves those three states to Mesa's software path and the verifier refuses the bits.

### 6.2 Depth, stencil and colour buffers

| Register | Field | Meaning | Evidence |
| --- | --- | --- | --- |
| 0x8B08 | [11:0] | depth pitch in 32-bit words | [C:pitch] |
| | [18:16] | depth function, `GL_NEVER..GL_ALWAYS` minus 0x200 | [C:zfuncs] |
| | [31:20] | layout: `0xF00` 16-bit; `0xF08` (class 0x400) / `0xF18` (class 0x800) 32-bit depth; `0xF0B` / `0xF1F` the 24/8 format with stencil | [C:depthclr/pf10 d_clear1; stencil/pf6 s_refmask] |
| 0x8B0C | [31:24], [23:0] | the context's shadow word (below, round 5): [31:24] the stencil write mask as last derived or `0xFF`, [23:0] `0xFFFFFF` or `0`; written twice in every state block; the 3D clear's own words in Section 7.2 | [C:stencil/s_wmask `0x0F000000`, s_clear_mask; zso_* scenes] |
| 0x8B14 | | depth buffer address / 4 | [C:pitch, VM base sweep] |
| 0x8B50 | [26:24], [15:8], [7:0] | stencil function (`GL_NEVER..` minus 0x200), reference, value mask | [C:stencil/s_refmask `0x02005A3C`] |
| 0x8B54 | [31:24], [23:20], [19:16], [15:12] | write mask, fail, depth-fail, depth-pass operation: 0 KEEP, 1 ZERO, 2 REPLACE, 3 INCR, 4 DECR, 5 INVERT, 6 INCR_WRAP, 7 DECR_WRAP | [C:stencil/s_op_idi `0xFF345000`, s_op_wrap `0xFF670000`, s_op_z `0xFF234000`] |
| 0x8B18 | [26:24] | alpha function, `GL_NEVER..GL_ALWAYS` minus 0x200 | [C:blends] |
| | [23:16] | alpha reference, 0-255 | [C:blends] |
| 0x8B20 | [11:0] | colour pitch in 32-bit words | [C:pitch, tri320] |
| | [23:16] | colour format: `0x33` A8R8G8B8, `0x00` R5G6B5 | [C:bpp16] |
| | [31:24] | `0x0C` | [C] |
| 0x8B24 | | colour write mask, one byte per channel A, R, G, B (`0xFF` writes) | [C:blends colormask] |
| 0x8B28 | | colour buffer address / 2 | [C:pitch, VM base sweep] |
| 0x8B5C | [7:4], [3:0] | source and destination blend factor: 0 ZERO, 1 ONE, 2 SRC_COLOR, 3 ONE_MINUS_SRC_COLOR, 4 SRC_ALPHA, 5 ONE_MINUS_SRC_ALPHA, 6 DST_ALPHA, 7 ONE_MINUS_DST_ALPHA, 8 DST_COLOR, 9 ONE_MINUS_DST_COLOR, 10 SRC_ALPHA_SATURATE; bit 20 set while blending | [C:blends, all eight pairs] |
| 0x8B60 | | `0` (written with 0x8B5C) | [C] |

32-bit depth encoding. The ICD's 32-bit depth word is a 26-bit floating value: the binary32 bits of z
shifted right by four with the exponent rebased, so that 1.0 is `0x02000000`, 0.5 `0x01F80000`, 0.25
`0x01F00000` and 0.75 `0x01FC0000`; decoding is `((word & 0x03FFFFFF) + 0x01F80000) << 4` as binary32
[C:zread/pf10, the ICD's own CPU read-back of planted words; depthclr/pf10 for the 2D clear value]. CiukiOS
uses this encoding for the 32-bit layout (`sis315_depth32_encode`/`_decode`).

The 24/8 format (round 4, lead decision 1: CiukiOS does what the ICD does). The ICD keeps a 24/8 surface
in the plain 32-bit layout `0xF08`/`0xF18` until the context's first stencil use, and then in the stencil
layout `0xF0B`/`0xF1F` for the rest of the context:

- The switch is one routine, 0x69077BB4, called from `glEnable(GL_STENCIL_TEST)` [D:0x69103B56] and from
  `glClearStencil` when the value masked to the stencil bits is not zero [D:0x6910055A]. It runs once per
  context (flag 0x10 of the context byte +0x15F85, tested at 0x69077BB4 and set at 0x69077C5F), only in
  `GL_RENDER` mode with a stencil buffer [D:0x69077BC1-0x69077BD8].
- It shifts every 32-bit word of the depth buffer right by two on the CPU [D:0x69077C01] and the depth
  clear value the same way [D:0x69077C4E], then writes 0x8B08 bits [26:20] = `0x0B` (class 0x400) or
  `0x1F` (class 0x800) [D:0x69077C16-0x69077C86]. A global option byte (0x691DB734 bit 4) would add
  bit 21/26; the captures never show it.
- Captures: depth draws and depth clears before the switch use `0xF08`/`0xF18` and the 2D fill of the
  32-bit word [C:zslayout/l_depth, l_zclear0; depthclr/pf6]; `glEnable(GL_STENCIL_TEST)` switches
  [C:zslayout/l_sten_on], `glClearStencil(5)` alone switches [C:zstrigger/t_cs5]; disabling stencil,
  depth clears and later draws keep the stencil layout [C:zslayout/l_sten_off, l_zclear1, l_after_z1,
  l_nodepth; stencil/s_off]; after the switch depth clears use the 3D clear of 7.2
  [C:zslayout/l_zclear1]; a stencil clear to 0 before the switch emits nothing [C:zstrigger/t_cs0];
  formats without stencil never switch [C:zslayout/pf10].
- The conversion, observed: 32-bit words planted in the depth surface before `glEnable(GL_STENCIL_TEST)`
  read back shifted right by two after it (`0x02000000` to `0x00800000`, `0x01F80000` to `0x007E0000`),
  upper bits included, and are not shifted again by a second enable [C:zslayout ZSWORD lines].

Round 5 (lead decision 1, what the ICD emits around the switch). Nothing but those two calls switches:
when they are made in `GL_SELECT` mode the surface stays in the 32-bit layout for the rest of the context, a
later stencil clear emits nothing, a depth and stencil clear only the 2D depth fill, and a stencil draw is sent
with the stencil-test bit in the 32-bit layout [C:zsel/q_sclear, q_zsclear, q_sdraw, q_sclear2]. A stencil
clear before the switch emits only a state block (no packet, no clear) [C:zstrigger/t_cs0, zstop/p_cs0] and
leaves the depth words as they are; the ICD relies on bits 26-31 of the 32-bit words being zero (every 32-bit
depth write and 2D fill leaves them zero, Section 6.2 encoding), which the shift at the switch turns into
stencil 0: words planted with zero top bits read stencil 0 after the switch, the same words planted with bits
26-31 set read stencil `0x3F` [C:zstop ZSWORD lines, pinned by `test_stencil_clear_zero_and_select_mode`].
CiukiOS emits exactly that: no switch and no command for a stencil clear before the switch, the depth fill
alone with a depth clear, and the whole-word shift at the switch. Round 6 (lead decision 1) removed the one
difference round 5 left: CiukiOS now sends the vendor's stencil draw in the 32-bit layout as well, and the
verifier admits the stencil-test bit on the binding's 32-bit depth surface in either layout (the surface,
depth control word and clip checks are unchanged, so no write leaves the depth surface; a 16-bit depth
surface still refuses it). What the chip does with stencil in the 32-bit layout is exact-chip item E14.
`glPopAttrib` restoring a stencil test first enabled in `GL_SELECT` does not switch either, whether
`GL_ENABLE_BIT` or `GL_STENCIL_BUFFER_BIT` was pushed: the following stencil draws are again sent in the
32-bit layout with the stencil-test bit, and a non-zero `glClearStencil` in `GL_RENDER` then switches
[C:zpop/r_sel, r_pop, r_pop2, r_sclear]. Mesa 6.5.3's `glPopAttrib` restores the enable without going
through `glEnable` (`attrib.c`), so the CiukiOS glue does not switch there either.

Round 6, the pixel operations (scenes zpx, zpx_draw, zpx_copy, zpx_bitmap, zpxdepth, both classes alike).
`glDrawPixels` and `glCopyPixels` run on the CPU: they emit no command and lock the colour and depth surfaces
through DirectDraw [C:zpx/v_draw32 .. v_copy: no packet]. The values they store, with destination words planted
as `0x5C123456`, source words as `(0x30 + i) << 24 | 0x00ABCDEF` and the stencil write mask at `0x0F`:

- `GL_STENCIL_INDEX` draws and copies replace bits [31:24] under the write mask and keep bits [23:0], in the
  32-bit layout (before the switch) as in the stencil layout, without the stencil test or operation (GL's rule
  for stencil-index writes): indices `0x11..0x44` give `0x51123456..0x54123456`, copies give
  `0x50123456..0x53123456` [C:zpx draw32, copy32, draw, copy];
- `glReadPixels(GL_STENCIL_INDEX)` returns bits [31:24] in both layouts (`0x30..0x33`) [C:zpx read32, read];
- a colour draw with the stencil test on (REPLACE `0x5A`, write mask `0x0F`) and depth writes off applies the
  stencil operation to bits [31:24] and leaves bits [23:0]: `0x5A123456` [C:zpx rgba];
- when the CPU path writes depth it writes the whole word as an unsigned 32-bit depth (raster z 0, window depth
  0.5: `0x80000000`; 0.5: `0xC0000000`), in both layouts, and then applies the stencil operation to bits
  [31:24] of that word (`0x8A000000`); in the 32-bit layout with the default unpack alignment of 4 it writes no
  depth at all [C:zpxdepth]. This disagrees with the 3D engine's depth encodings (both layouts) and is not
  copied (report, decision item).

The 28 stored values of the first three items are the `zs_pix_expect` table of `zs_orders.inc`; the CiukiOS
renderer stores the same through Mesa's spans (`sis315_spans.c`: the stencil is bits [31:24] in both layouts;
the depth spans leave a word that reads back unchanged, because swrast writes back the whole row it read even
where the depth mask is off). Both pixel operations validate the ICD's state first, so they move the 0x8B0C
shadow exactly as a draw does (stencil on, depth writes off: `0xFF000000` at the next draw)
[C:zpx_draw/w_after, zpx_copy/w_after]. `glBitmap` is drawn by the 3D engine (Section 7.3), validates the same way
and leaves the stencil derive pending, so the next validation puts the write mask back into bits [31:24] over the
cleared low bits (`0x0F000000`) [C:zpx_bitmap/w_op, w_after]. CiukiOS: `sis315_render.c draw_pixels, copy_pixels,
bitmap` (round 7: the bitmap on the chip, Section 7.3).

Round 7, the other validation points. Round 6's scenes set the raster position after turning the depth mask off,
and `glRasterPos` validates too, so they did not isolate the pixel operations; round 7 sets it first and adds a
control in which nothing runs between the two depth-mask calls (the shadow keeps `0x0FFFFFFF`) [C:zpx_none]; the
draw, copy and bitmap rows keep their values [C:zpx_draw, zpx_copy, zpx_bitmap]. Then, both classes alike:
`glReadPixels` validates, whatever it reads (stencil, depth or colour) [C:zpx_read, zpx_readz, zpx_readc]; its
entry (dispatch slot 256, 0x6910688C) makes the same five calls before the read as `glDrawPixels` (slot 257,
0x691067B4) [D:0x691068FB-0x69106918, 0x6910684C-0x69106869]. `glRasterPos` validates, also for a position
outside the view volume, and so does `glWindowPos2iARB` (the ICD exports the `glWindowPos*ARB` names; the
`MESA` names resolve to NULL) [C:zpx_rpos, zpx_wpos]; `glFlush` and `glFinish` do not. A raster position set in
`GL_SELECT` validates as well and leaves the stencil derive pending (`0x0F000000` at the next draw)
[C:zpx_rpos_sel]; a `glRenderMode` round trip alone does nothing. CiukiOS: `Driver.ReadPixels` validates, and every
`glRasterPos*` and `glWindowPos*` entry of the context's dispatch table validates first (in `GL_SELECT` with the
derive left pending; the four-component `glWindowPos4*MESA` forms, which the ICD does not export, the same, a
CiukiOS addition); the zs tables hold 110 marks, all matched by Mesa with the CiukiOS renderer. Round 8: a raster
position set in `GL_FEEDBACK` acts exactly as in `GL_SELECT` (validates, derive left pending: `0x0F000000` at the
next draw) [C:zpx_rpos_fb, both classes], and the control without the raster position (`glFeedbackBuffer` and a
`GL_FEEDBACK` round trip) leaves the shadow unchanged (`0x0FFFFFFF`) [C:zpx_fb_none]. CiukiOS's raster-position
wrappers do the same in `GL_FEEDBACK`; the zs tables hold 116 marks, all matched. The ICD exports no separate-stencil entry point:
`DrvGetProcAddress` returns NULL for `glStencilFuncSeparate`, `glStencilOpSeparate`, `glStencilMaskSeparate`,
`glStencilFuncSeparateATI`, `glStencilOpSeparateATI` and `glActiveStencilFaceEXT` (`glBlendColorEXT` resolves)
[C:zgpa]. CiukiOS keeps Mesa's GL 2.0 entry points (no feature is gated) and, as a CiukiOS addition, has them
re-derive the shadow like the one-face calls.

The 0x8B0C shadow (round 5, lead decision 2). The ICD never computes 0x8B0C from the current GL state alone:
it keeps the register's value in its context (+0x157AC, emitted by the state block at [D:0x6901306D,
0x6901317F]) and changes it at three places only:

- context creation: `0xFFFFFFFF` [D:0x69017DC3];
- the stencil derive (0x690778D0, the context's table slot +0x6FDC, called in the validation pass at
  [D:0x69097747]): bits [31:24] = the GL stencil write mask, bits [23:0] kept [D:0x69077953-0x69077967];
- the depth validation that follows it in the same pass (0x69070E74, the context's slot +0x396C, called at
  [D:0x69097757] and [D:0x69073E2A]): when stencil is enabled and depth is not written (depth test off or depth
  mask off) the word becomes `0xFF000000`, together with 0x8B00 bit 20 and 0x8B04 bit 11
  [D:0x69070F4A-0x69070F7F]; otherwise the word is left alone.

Bits [23:0] therefore never return to `0xFFFFFF` once a draw (or a clear) has run with stencil on and no depth
writes, and bits [31:24] hold `0xFF` rather than the write mask until the next stencil call. The captures
settle when each step runs [C:zso_ds, zso_sd, zso_mask, zso_nodraw, zso_clr, zso_clr0, zso_clrmask, zso_trig;
both classes alike; the marks are the table of `tests/host/sis315_vendor/zs_orders.inc`, 64 in round 5 and 89
with round 6's zpop and zpx scenes]: the derive runs
after every `glStencilFunc`, `glStencilOp`, `glStencilMask`, `glClearStencil`, `glEnable`/`glDisable
(GL_STENCIL_TEST)` and `glPopAttrib` (whatever group was pushed), redundant calls included, also with stencil
disabled (`0x0FFFFFFF` after `glStencilMask(0x0F)` alone), and never after `glDepthMask`, `glDepthFunc`,
`glEnable`/`glDisable(GL_DEPTH_TEST)`, `glPushAttrib` or `glClear`; the validation runs at every draw and every
`glClear` (a colour clear with stencil on and depth off already sets `0xFF000000` [C:zso_nodraw/d_after]).
Examples: depth then stencil enabled gives `0xFFFFFFFF` [C:zso_ds/a_ds]; stencil then depth gives
`0xFF000000` [C:zso_sd/b_d]; with the write mask at `0x33` and depth enabled after stencil the word stays
`0xFF000000` while 0x8B54 carries `0x33` [C:zso_mask/c_don]. Formats without stencil always send
`0xFFFFFFFF` [C:zso_mask pf10]. CiukiOS keeps the same shadow (`sis315_zs_validate`; the Mesa glue holds it
per context, wraps those GL entry points in the context's dispatch table because Mesa drops redundant calls
before its driver hooks, and validates at every draw and `glClear` in `GL_RENDER`); `test_mesa_653_renderer`
runs the same scenes through Mesa 6.5.3 and compares the marks with the vendor's words (round 6: 88 of 89, all but
the vendor's hardware `glBitmap`, plus the 28 stored pixel values).
What the chip does with a word whose bits [23:0] are zero while 0x8B04 bit 11 is clear (depth then written
by GL's rules, or not at all) is part of exact-chip item E10; the host model writes depth whenever bit 11 is
clear and, when it is set, only if bits [23:0] are `0xFFFFFF`.

So the 24/8 depth field in the stencil layout is the 32-bit encoding shifted right by two in bits
[23:0] (1.0 is `0x00800000`), with the stencil in [31:24]; this is the vendor driver's own conversion.
The ICD's CPU read-back decodes bits [25:0] for both layouts [C:zread/pf6], which is correct only for
the 32-bit layout; what the chip itself does with bits 24-25 in the stencil layout stays exact-chip item
E10. CiukiOS: `struct sis315_target.stencil_layout` (the encoder emits `0xF08`/`0xF18` and the 2D depth
fill until it is set, `0xF0B`/`0xF1F` and the 3D clear afterwards; round 6: stencil draws before it are emitted
in the 32-bit layout, as the ICD's [C:zsel/q_sdraw]);
the Mesa glue switches on `glEnable(GL_STENCIL_TEST)` and on a non-zero `glClearStencil` in `GL_RENDER` (round 5:
at those GL entry points, redundant calls included, and nowhere else; round 4's CiukiOS addition that also
switched at a stencil draw, swrast span or clear finding the surface unswitched is gone); the platform shifts
the depth plane through its span transfers (`sis315_planes_stencil_layout`, `sis315_dri.c t_stencil_layout`).

### 6.3 Texture units

The ICD drives two texture units; unit 0's registers start at 0x8BA0 and unit 1's at 0x8C00 (offset +0x60
per unit; units 2 and 3 at 0x8C60 and 0x8CC0 are only initialised) [C:multitex, mtenv]. The vertex carries
one s, t pair per enabled unit (Section 4). Unit 1 combines the output of unit 0 (Section 6.5). The ICD
enables unit 1 alone by moving nothing (0x8B00 bit 9 only, Section 6.1); CiukiOS leaves that to Mesa.

### 6.4 Texture registers (offsets from the unit base)

| Offset | Field | Meaning | Evidence |
| --- | --- | --- | --- |
| +0x00 | [31:24] | format: `0x73` A8R8G8B8, `0x74` X8R8G8B8 (alpha ignored, stored `0xFF`), `0x63` A4R4G4B4, `0x60` X1R5G5B5 | [C:formats, texel dumps] |
| | [23:16] | wrap, s in the odd bits, t in the even bits: repeat s `0x01` / t `0x02`, mirror `0x04` / `0x08`, clamp to edge `0x10` / `0x20`, border `0x44` / `0x88`; `GL_CLAMP` is sent as clamp to edge | [C:wrap, all 25 pairs] |
| | [11:8] | number of mipmap levels minus one | [C:mip/m_nn] |
| | [7:0] | stage word: unit 0 `0x04` (class 0x400) or `0x01` (class 0x800), `0x01` when both units are enabled; unit 1 `0x00` | [C:formats, multitex] |
| +0x04 | | filter: bit 15 minification linear, bit 18 magnification linear, [17:16] mipmapping `1` nearest level, `2` linear between levels | [C:filters, all twelve pairs] |
| +0x08 | | size: `(width << 12) | height` (powers of two up to 2048); class 0x800 adds `0x01000000` | [C:tex, narrow] |
| +0x14 | | `0xFFFFFFFF` in the first draw after the texture's texels changed, `0` in later draws (a texture-cache invalidate, exact-chip item E13) | [C:formats (every mark), envc/c_zero then c_red] |
| +0x18 + 4l | | address of level l (bytes, VM base included), l = 0..11 | [C:mip, narrow] |
| +0x48 + 2l | | pitch halfwords, two levels per register (level l in the high half when l is even): `log2(pitch) << 9 | 1` | [C:narrow, mip] |

Formats the ICD chooses for each GL internal format [C:formats, pinned by the vendor test]: `GL_RGBA4` A4R4G4B4;
`GL_RGB5`, `GL_R3_G3_B2` and `GL_RGB` given as `GL_UNSIGNED_SHORT_5_6_5` X1R5G5B5; formats without alpha
(`GL_RGB`, `GL_RGB8`, `GL_LUMINANCE`, `GL_LUMINANCE4/8`) X8R8G8B8; every format with alpha (including
`GL_RGB5_A1`, `GL_RGBA2`, `GL_ALPHA`, `GL_INTENSITY`, `GL_LUMINANCE_ALPHA`) A8R8G8B8. Luminance and
intensity texels are replicated into R, G and B (and A for intensity) [C:formats texel dumps x_l8, x_i8].
CiukiOS uploads in the same formats.

Texture pitch (round 4, lead decision 2). No register carries the row pitch of level 0 other than the pitch
halfwords, which hold its base-two logarithm, so the pitch is a power of two. The ICD does not choose
it: each texture level is a DirectDraw surface, and the ICD programs the logarithm of the pitch that
DirectDraw returns, with no minimum of its own. With the harness's DirectDraw stand-in returning 4-byte
and 8-byte aligned pitches, a 1x1 A8R8G8B8 texture is programmed with `log2 = 2` (`0x0401`) and `3`
(`0x0601`), a 2x2 with `3`, an 8x8 X1R5G5B5 with `4` [C:narrow at 4- and 8-byte alignment, pinned by
`test_texture_pitch_from_directdraw`]. The vendor's pitch therefore comes from its display driver: in
`sisgrv.dll`'s DdCreateSurface (DD_CALLBACKS.CreateSurface written at [V:0x2FF70], the function at
[V:0x47AC2]) a surface with its own RGB pixel format (DDRAWISURF_HASPIXELFORMAT [V:0x47D10], DDPF_RGB
[V:0x47FD5]) gets `lPitch = (dwRGBBitCount * wWidth / 8 + 15) & ~15` [V:0x47FF5-0x48021], and a surface
in the primary's format the same rounding [V:0x480D7-0x480F9] (offsets of `DD_SURFACE_GLOBAL` per the
Windows DDK `ddrawint.h`: `lPitch` +0x0C, `wHeight` +0x18, `wWidth` +0x1C, `ddpfSurface` +0x24). The
vendor's minimum texture pitch is 16 bytes. CiukiOS stores each level at the same pitch
(`sis315_texture_pitch`: row bytes rounded up to 16; for the power-of-two widths of GL 1.x the row
bytes with a 16-byte minimum), 16-byte aligned. Whether the chip also samples correctly at the 4- and
8-byte pitches the field can express is not needed and stays untested (E9).

### 6.5 Texture environment (combiners)

Class 0x400 has one colour and one alpha combiner word per unit (unit 0 0x8D34/0x8D44, unit 1
0x8D38/0x8D48) and one environment colour for both units (0x8D30, A8R8G8B8); class 0x800 has two words per
combiner (unit 0 colour 0x8DB0/0x8DB4, alpha 0x8DF0/0x8DF4; unit 1 0x8DB8/0x8DBC, 0x8DF8/0x8DFC) and one
environment colour per unit (0x8D90, 0x8D94) [C:texenv, mtenv, envc]. The words per operation (C the
incoming colour: the fragment for unit 0, unit 0's result for unit 1; t the texel; c the environment colour):

| Operation | 0x400 unit 0 | 0x400 unit 1 | 0x800 unit 0 | 0x800 unit 1 |
| --- | --- | --- | --- | --- |
| colour C | `0x50510500` | `0x50510500` | `0x01002101/0x0A008080` | `0x01002101/0x0A008080` |
| colour C * Ct | `0x50560500` | `0x50570500` | `0x00002101/0x0A068080` | `0x00002101/0x0A078080` |
| colour Ct | `0x60510500` | `0x70510500` | `0x01002101/0x0C008080` | `0x01002101/0x0E008080` |
| colour C(1-At)+Ct At | `0x61469401` | `0x71479401` | `0x01006101/0x0AE686A6` | `0x01006101/0x0AE787A7` |
| colour C(1-Ct)+Cc Ct | `0x21461401` | `0x21471401` | `0x01006101/0x0AC68692` | `0x01006101/0x0AC78793` |
| colour C + Ct | `0x51810500` | `0x51C10500` | `0x01016101/0x0AC08680` | `0x01016101/0x0AC08780` |
| alpha A | `0x50C43000` | `0x50C43000` | as colour C | as colour C |
| alpha A * At | `0x50D83000` | `0x50DC3000` | as colour C * Ct | as colour C * Ct |
| alpha At | `0x60C43000` | `0x70C43000` | as colour Ct | as colour Ct |
| alpha A(1-At)+Ac At | `0x2298A001` | `0x229CA001` | not expressed | not expressed |
| alpha A + At | `0x50C4C000` | `0x50C4D000` | as colour C + Ct | as colour C + Ct |

The GL 1.3 environment table (OpenGL 1.3 specification, tables 3.22 and 3.23) maps onto these per base
format: MODULATE, REPLACE, DECAL (RGB and RGBA only), BLEND and ADD, with C passed through for alpha
textures. Untextured draws keep the initialisation words `0x60510500/0x18C6A000` (class 0x400); a class
0x800 draw with one unit writes unit 1's words as `0/0x00008080`. The ICD's words for DECAL on luminance or
alpha textures (undefined in GL) and the class 0x800 alpha BLEND of intensity textures are not used by
CiukiOS [C:texenv/e_lum_decal, e_int_blend].

### 6.6 Fog

0x8B00 bit 3 enables fog; 0x9A00 carries the mode in bits [19:17]: `0x00004000` off, `0x000E4000` linear,
`0x00064000` EXP, `0x000A4000` EXP2. 0x9A54 is the linear end, 0x9A58 `1 / (end - start)`, 0x9A5C
`-density * log2(e)` (EXP) or `-density^2 * log2(e)` (EXP2), all binary32; 0x8B3C is `0x04000000 | R8G8B8`
fog colour; 0x8B40, 0x8B44, 0x8B48 are written `0` with it [C:fog2/f_linear, f_linear2, f_exp, f_exp_d,
f_exp2, both classes, pinned by the vendor test]. The ICD writes all three parameters from its current state;
CiukiOS writes the same values. The fog distance is the eye-space z of the model-view (Section 5); the
chip's per-vertex or per-pixel evaluation and its use of |z| are exact-chip item E7.

### 6.7 Registers with fixed values

Registers with one fixed value [C: identical in every capture of the class]. CiukiOS writes exactly these
values and the verifier refuses any other:

| Register | Class 0x400 | Class 0x800 | Where |
| --- | --- | --- | --- |
| 0x8A84 | `0x04000000` | `0x84060000` | initialisation and every draw |
| 0x8A88 | `0x3F800000` | `0x3F800000` | every draw |
| 0x8A8C, 0x8AA4, 0x8AA8, 0x8AD4, 0x8AD8 | - | `0x40000000`, `0x0000FFFF`, `0`, `0`, `0` | class 0x800 draws |
| 0x8AE4 | `0` | `0` | every draw |
| 0x8AB4 | `0` | `0` | every unlit draw (lit layouts: Section 5.1) |
| 0x8B38 | `0x00008000` | `0x00008000` | initialisation |
| 0x8B90, 0x8B94, 0x8B98 | `0x00F0F0F0`, `0x0000F0F0`, `0xF1111F1F` | `0xFE000000`, `0x0000F0F0`, `0xF1111F1F` | every draw |
| 0x8B9C, 0x8D78, 0x8D7C, 0x8D80, 0x8E90, 0x9900 | - | `0xFE000031`, `0x3F800000`, `0x42800000`, `0x3F800000`, `0xF8000018`, `0` | class 0x800 draws |
| 0x8C60, 0x8CC0 | `0x00030000` | `0x00030000` | initialisation (units 2-3) |
| 0x8C64, 0x8C68, 0x8CC4, 0x8CC8 | `0` | `0` | initialisation |
| 0x8D3C, 0x8D40 | `0x14515400` | `0x14515400` | initialisation (units 2-3 combiners) |
| 0x8D4C, 0x8D50 | `0x18C6A000` | `0x18C6A000` | initialisation |
| 0x8D60 | `2` | `3` | end and flush sequences |
| 0x8D98-0x8DAC | - | `0` | class 0x800 texture state |
| 0x9400 | `0` (initialisation), `0x20` (unlit draws) | `0` | lit draws: Section 5.1 |
| 0x9404 | `0x0002A808` (bit 3 clear while culling) | `0x00135008` (same) | every draw |
| 0x9940, 0x994C, 0x9944, 0x9948 | - | `0x3F800000`, `0x3F800000`, `0`, `0` | class 0x800 initialisation |
| 0x9A04, 0x9A10-0x9AAC | GL's initial lighting state until a program changes it | same | round 9: no longer fixed (Section 5.1); the earlier constants were GL's initial material and light-model ambient, `0x434C0000` = 0.8 * 255 |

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
value: the 16-bit value `z * 65535`, or the 32-bit encoding of Section 6.2 [C:depthclr/pf2, pf10]. The fill
covers the scissor box when one is set [C:depthclr/d_clear_half].

### 7.1 The state block before a clear (round 13)

A `glClear` validates the ICD's state. While no draw has sent its state block since the command buffer began (a new
buffer, or the context's first `glClear`), the ICD sends its state block before the first fill of the clear
[C:zcap/c0_clr, zclb/b_l0-b_l2, b_blend, b_alpha, b_fog, b_depth, b_sc, b_cc, b_l3, b_l6, u_clr; depthclr,
zread, zsel, zslayout, zso_nodraw, zlitcm2/c2_probe156: every clear that opens a buffer in the 438 captures]:
- the block is exactly the one the next draw sends again: every record before 0x8AE8 (on class 0x800 without the
  0x8A84 the draw sends after it), 87 registers on class 0x400 and 108 on class 0x800 in the plain state, more
  with texturing, blending, the alpha test, fog or lighting (`test_sis315_vendor.py`
  `test_clear_block_and_unlit_slots`);
- one block for the colour and depth fills of one `glClear` [C:zclb/b_depth, depthclr/d_clear_cz]; a second
  `glClear` before any draw sends the block again [C:zclb/b_cc];
- after a draw in the same buffer no block, also when the state changed in between: the changed registers follow
  the fill [C:zclb/b_mid, b_mid2, b_midst; zpkt/l_p156; zpkc/k14];
- the fill's end sequence (Section 6) carries the enable and state words of the validated state (0x8B04
  `0x0279A140`/`0x02592140`, 0x8B00 `0x402000E0` x 8 and `0x000000A0` in the plain state on class 0x400), not
  zeros [C:zclb, zpkt/l_p156]; only the fill the ICD issues when the context is created, before any validation,
  ends with zeros [C:clear, the first fill of every scene].

**CiukiOS** (`sis315_render.c` `clear`, `clear_state`, `emit_fill`; `sis315_emit.c` `sis315_emit_clear_state`,
`sis315_emit_fill_words`): the clear computes the state a draw would have (lit on the chip when the chip can light
it) and, while no draw has been appended since the submission began (`drawn`), sends that state's block before its
first fill; every fill's end sequence carries the state's words. When the state is outside the hardware path or a
unit's texture is not in the texture heap (a clear uploads nothing), the clear sends no block and zero end words,
as before. The block carries CiukiOS's complete-state records (the words "Packet capacity" leaves out of the
position), and its material words take the batch colour of the last draw when colour material is on; the next draw
sends its own block in either case. The 3D clear of Section 7.2 keeps its own block.

### 7.2 The 3D clear of the 24/8 surface

Once a 24/8 surface is in the stencil layout (Section 6.2), the ICD clears its depth and stencil with the
3D engine, never with the 2D fill [C:stencil/s_clear, s_clear_zs, s_clear_mask; zslayout/l_zclear1,
l_sclear; both classes] (before the switch its depth is cleared as the 32-bit format, with the 2D fill of
Section 7 [C:zslayout/l_zclear0]): a complete state block, then 0x8B00 =
`0x00500000` (depth/stencil write and stencil test only), 0x8B04 = `0x00596140` (class 0x400) or
`0x06006040` (class 0x800) plus bit 11 unless both depth and stencil are cleared, the colour surface with 0x8B24 = `0`
(no colour write), 0x8B08 with function ALWAYS, 0x8B0C (round 5, below), 0x8B50 = `0x07000000 | value << 8 | 0xFF` (ALWAYS), 0x8B54 =
`0x00222000` (REPLACE), the clip rectangle of the cleared area, and the pre-transformed quad of Section 4
with z the clear depth.

The clip words of the 3D clear (round 7). Unlike a draw's clip (the last pixel, Section 5), the clear's clip names
the end of the cleared rectangle, one column and one row past its last pixel, in 0x8B64/0x8B68 and in class
0x800's floats 0x8D68-0x8D74: the whole window gives `0..W` and `0..H`, a scissored clear the scissor box's end, a
box crossing the window's edges the clipped box's end [C:zclip/x_full, x_sc, x_sc_s, x_sc_z, x_sc_edge, x_sc_neg,
x_sc_1, x_vp; every whole-window clear of the stencil, zslayout and zso scenes; both classes]; an empty scissor box
sends a state block with an empty clip (`0x002000FF` for a 256-row window, 0x8B68 `0xFFFFFFFF`) and no clear
[C:zclip/x_sc_empty]. The quad's corners are the same rectangle; with the engine's pixel centres at integer
coordinates and the top-left rule (Section 5, the host model's reading) the quad covers exactly the rectangle and
the extra clip column and row are never reached. CiukiOS emits the same words (round 3 had named the last pixel,
and the verifier refused the vendor's maximum, which equals the drawable's size for any clear reaching the right
or bottom edge). The verifier admits a clip maximum equal to the drawable's size only on the clear quad (0x8ADC
`0x48`, no colour writes), and only when the bytes such a pixel could reach past the depth surface, at most one
pitch and one word, are inside the session's texture heap (which `sis315_3d_plan` places right after the depth
surface): if the chip did write that row, it would write the session's own memory (exact-chip item E5). A draw's
clip maximum must stay inside the drawable.

The clear's 0x8B0C and bit 11 (round 5; round 3 had written bit 11 for stencil-only clears alone and a 0x8B0C
in every clear) [C:zso_clr, zso_clr0, zso_clrmask; zslayout/l_zclear1]:

| Cleared | 0x8B04 bit 11 | 0x8B0C written by the clear block |
| --- | --- | --- |
| stencil only | set | `GL write mask << 24` (the GL mask even when the shadow's top byte is `0xFF` [C:zso_clrmask/h_st0]) |
| depth only | set | `0x00FFFFFF`, whatever the write mask [C:zso_clr/e_z_mask] |
| depth and stencil | clear | none: the clear runs under the shadow word of its state block, `0xFF000000` once bits [23:0] are lost [C:zso_clr/e_zs, zso_clrmask/h_zs0] |

CiukiOS: `sis315_emit_clear3d` takes the shadow word for its state block and emits these words.

### 7.3 The hardware bitmap (round 7)

The ICD draws every `glBitmap` with the 3D engine [C:zbm, zpx_bitmap; both classes; the scene's marks are
listed in Section 9]. Its texels go into a bitmap cache, a 512x512 16-bit DirectDraw surface the ICD creates at the
first bitmap and fills in order (each bitmap 16-byte aligned after the previous one) [C:zbm addresses]. The
sequence, when the state is dirty: the complete state block and flush of a triangle-list draw of the current
state (Section 6, with the triangle primitive and vertex-format words), then the bitmap block, the vertex packet,
the end sequence, and a restore; with a clean state the bitmap block follows the previous draw directly.

| Words | Bitmap block | Evidence |
| --- | --- | --- |
| 0x8B00 | the draw's enable word with `0x1400` set and bits 9 and 11 clear (texture unit 0 without bit 9, no culling; unit 1's bit 13 stays when two units are enabled) | [C:zbm/bm_basic, bm_cull, bm_mt, bm_fog, bm_blend, bm_depth] |
| 0x8B04 | the draw's state word plus bit 28 | [C:zbm] |
| 0x8B20, 0x8B28, 0x8A84 | colour control, colour address (front or back), the class constant | [C:zbm/bm_front] |
| 0x8BA0 | `0x62030004` (class 0x400) / `0x62030001` (class 0x800): format `0x62`, repeat, one level | [C:zbm] |
| 0x8BA4, 0x8BB4 | `0` (nearest; no invalidate) | [C:zbm] |
| 0x8BA8 | size `w << 12 | h` (class 0x800 plus `0x01000000`), w = max(8, next power of two of the width), h the next power of two of the height | [C:zbm/bm_13x5, bm_1x1, bm_9x1, bm_33x17, bm_64x64, bm_300x3, bm_3x200, bm_1100x2, bm_600x40] |
| 0x8AAC, 0x8AB0, 0x8AE8, 0x8ADC, 0x8AE0 | `0x7F`, `0x09863210`, the quad primitive (`0x300000A8` / `0x30000428`), `0`, `0x00700000` (seven-word vertices) | [C:zbm] |
| 0x8BB8, 0x8BE8 | the texels' address; the pitch halfword of a pitch of `2 * w` bytes | [C:zbm] |
| 0x8BAC, 0x8BB0 | `0x80808080`, `0` | [C:zbm] |

The vertex packet holds six seven-word vertices (component layout `0x09863210`: x, y, z, 1/w, colour, s, t): the
corners (left, bottom), (left, top), (right, top), (left, bottom), (right, top), (right, bottom), where, for the
GL raster position (x_r, y_r) and origin (x_o, y_o) in a window of height H, left = x_r - x_o - 0.5, right = left +
width, bottom = H - (y_r - y_o) - 0.5 - 2^-11 (binary32, the class 0x400 viewport's offset convention, in both
classes), top = bottom - height; z the raster position's window depth, 1/w its clip w's reciprocal, the colour the
raster colour (A8R8G8B8, latched at `glRasterPos`), s = 0 or width / w, t = 0 at the bitmap's first row (bottom) or
height / h [C:zbm/bm_basic, bm_orig, bm_int, bm_13x5, bm_z, bm_w, bm_1100x2, bm_600x40, bm_colour]. The colour
channels are v * 255 rounded to binary32 and then to the nearest integer, ties to even, except v = 0.5, which gives
`0x7F` and which that rule does not explain (the conversion routine was not traced) [C:zbm/bm_qc, 1021 values per
class]. (The ICD's vertex colours follow another rule, Section 7.4 [C:zbm/vc_points, the same 1021 values on
points].)

After the packet: the end sequence of the draw's words (Section 6), then 0x8B00 and 0x8B04 again with the draw's
words, 0x8A84, and unit 0 restored: with a texture, 0x8BA0, 0x8BA4, 0x8BA8, 0x8BB4 (the value last sent), 0x8BB8 and
0x8BE8 as the state programmed them (level 0's address and the first pitch word only, also for a mipmapped
texture); without one, `0xFFFFFFFF` to 0x8BA0, 0x8BA4, 0x8BA8 and 0x8BB4 [C:zbm/bm_tex, bm_mip, bm_mt, bm_basic].
No combiner word is written for the bitmap.

The texels: format `0x62`, 16 bits each, `0xFFFF` for a set bit and `0` for a clear one, each texture row the bits
of the bitmap row's bytes, most significant first (so also the bits past the width in its last byte), then zeros;
rows past the height are zero [C:zbm texel dumps, bm_basic, bm_13x5, bm_1x1, bm_9x1]. The ICD reads the rows
tightly packed whatever `GL_UNPACK_ALIGNMENT`, `_ROW_LENGTH`, `_SKIP_ROWS`, `_SKIP_PIXELS` and `_LSB_FIRST` say,
also when they were set before a draw [C:zbm/bm_lsb, bm_skip, bm_align4, bm_lsb_tri, bm_lsb_next, bm_align4_tri;
a scratch probe with the default alignment never changed].

Recorded and not copied: a raster position outside the view volume (invalid in GL) still draws, at the last valid
position [C:zbm/bm_invalid]; in class 0x400 a triangle drawn after a bitmap in the same batch goes out under the
bitmap's seven-word vertex size, because the restore does not resend the primitive words (class 0x800 does)
[C:zbm/bm_tri_batch].

CiukiOS (`sis315_emit_bitmap`, `sis315_render.c hardware_bitmap`): the dirty-state sequence above for every bitmap
(CiukiOS sends the whole state with every draw), with the same block, vertex words, colour rule, end and restore;
the texels in the session's texture heap after the state's textures (the heap starts over, after the pending
stream ran, when it is full), uploaded at the vendor's size and pitch. Not copied: the texels follow GL's unpack
state (Mesa's `_mesa_unpack_bitmap`), because texel data that contradicts GL is not copied (round 7 lead decision
1); Mesa never calls the driver for an invalid raster position; bitmaps wider or higher than 2048, from a pixel
buffer object, or under a state the hardware path does not take go to Mesa's software path. The verifier admits
the block: format `0x62` only on unit 0 and only sampled by the quad; the quad only with its enable word, bit 28,
the seven-word layout and no culling; the texels inside the texture heap at the programmed pitch; unit 1, when its
bit is set, programmed and inside the heap; the restore's `0xFFFFFFFF` leaves unit 0 unprogrammed until it is
written again; 0x8BAC/0x8BB0 one value each; no combiner check for the quad. With the engine's pixel centres at
integer coordinates (the model's reading) the quad covers the pixels GL's floor() names when the raster position
minus the origin has a fraction below one half; at one half and above it covers the next pixel (E15).

### 7.4 Vertex colours (round 8)

Every vertex colour word (Section 4, word 3 of the four-word layout and the colour component of the others) is
made by one packer, 0x6901B39C, which reads four floats (red, green, blue, alpha) and returns A8R8G8B8; its
sibling 0x6901B300 packs red, green and blue the same way and sets alpha to `0xFF` [D:0x6901B39C-0x6901B465,
0x6901B300-0x6901B39B]. For each channel v it loads a constant c, adds v on the x87 (`fadd`) and stores the sum
as a float (`fstp DWORD`), then compares the stored word u as an unsigned integer [D:0x6901B3A0-0x6901B45B]:

| Channel | c | u >= `0x40000000` (sum >= 2, a negative sum, NaN) | u <= `0x3F800000` (sum <= 1) | otherwise |
| --- | --- | --- | --- | --- |
| red, green, blue | `1.0f` (`0x3F800000`, at 0x6900583C) | 255 | 0 | bits 22..15 of u |
| alpha | `0x3F7FFFEF` (1 - 17 * 2^-24, at 0x69005840) | 255 | 0 | bits 22..15 of u |

In steps of 1/256: red, green and blue are floor(v * 256) after v * 256 is rounded to a 2^-15 grid (ties to
even), so a value up to 2^-16 of a step below n already gives n; alpha is floor of (v - 17 * 2^-24) * 256 on
the same grid, so it is n - 1 at n / 256 and up to 2^-13 of a step above it (n at 2^-12 above). Round 7 read this as "trunc(v * 256), alpha one lower at 0.25, 0.5 and
0.75"; its 1021 values k / 1020 meet a step n / 256 only at those three points. Out of range: v = -1 gives
red, green and blue 0 and alpha 255 (its alpha sum is negative); v < -1 gives 255 in every channel; v >= 1
gives 255. The single-precision rounding of the sum is the only rounding: the x87 sum of two floats is exact
in its 64-bit significand whenever the result can depend on it.

Evidence [C:zvc, both classes, every value per channel]: the steps n / 256 (n = 0..256), one ulp below and
above each, n / 255, bands (n ± 2^-j) / 256 for j = 1..24 around 13 values of n (red, green and blue change at
-2^-15 and not at -2^-16; alpha at +2^-13 and not at +2^-12), a different value per channel, out-of-range
values (-3, -1.5, -1, -0.5, -1e-30, -0, 1 + 2^-23, 1.5, 2, 255, 1e30), and the entry paths `glColor4f`,
`glColor4d`, `glColor4fv`, `glColor3f` (alpha 255), `glColor4ub`/`glColor3ub` (n gives n), points, smooth and
flat triangles (each vertex keeps its own word), lines and vertex arrays of floats and of unsigned bytes. With
`GL_LIGHTING` the ICD sends no colour component: it lights on the chip (Section 5.1) with a six-word layout
`0x00543210` [C:zvc/v_lit]; since round 9 CiukiOS does the same, and packs the vertex colour of a lit vertex only
with colour material (its seven-word and longer layouts).

CiukiOS (`sis315_vertex_colour`, used by `sis315_render.c` for every vertex): the same constants, the same
single-precision sum (a volatile float store) and the same unsigned comparisons, on the colour Mesa hands to the
driver (a three-component colour has alpha 1, which packs to 255). Round 9, lead decision 1: the colour is first
clamped to [0, 1] as GL requires (the ICD's own pipeline hands its packer GL-clamped colours; Mesa 6.5.3 passes the
current colour unclamped when lighting is off), so a colour below -1 packs to 0, not to the packer's 255. The fog, environment and clear
colours keep their own rules (Sections 6.5, 6.6, 7).

## 8. Addresses and the VM base

Surface addresses in 0x8B14, 0x8B28, 0x8BB8 and the 2D packet are `VM base + offset`, where `offset` is the
surface's position in video memory and `VM base` the value the display driver returns for escape
sub-command 0x13 ("CMD_GET_VM_BASE") [D:0x6900cf04; C: sweeping the returned value moves every address by
the same amount]. What the real display driver returns is not observable without it: CiukiOS uses
`VM base = 0` (engine addresses are video-memory offsets, as for the public 2D engine,
[X:sis310_accel.h:302-307]); exact-chip item E2.

## 9. Interoperability harness (not shipped as part of the system)

The captures were made by a CiukiOS-written i386 Linux host program that maps the ICD at its preferred
base, provides its own implementations of the 111 Windows imports, a minimal DirectDraw 7 object model over
a simulated video memory, and a stand-in for the display driver's private escape 0x1100 (sub-commands
0x0C dispatch, 0x0D/0x11 engine enable and mode, 0x0F chip type, 0x12/0x15 AGP, 0x13 VM base, 0x17 engine
registers). It then calls the exported `Drv*` entry points and draws through the returned GL dispatch
table. Round 2 kept the harness in an ignored investigation tree. Round 3 (lead decision 2026-11-28) moved
the harness source, which is CiukiOS's own code, to `tests/host/sis315_vendor/`; the vendor binaries and
the captures stay outside git: `tests/host/test_sis315_vendor.py` copies the pinned `sisgl.dll` from the
owner's pack and regenerates every capture into the ignored `build/sis315-vendor/` on each run. Round 3
scenes: clip, cull, envc, filters, fog2, formats, mip, mtenv, multitex, mv, narrow, texenv, wrap, depthclr
(pixel formats 2, 6, 10), stencil (pixel format 6), zread. Round 4 scenes: zslayout (pixel formats 6 and
10: the layout around the first stencil use, with depth words planted in the surface and logged before
and after it), zstrigger (pixel format 6: `glClearStencil(0)` with a stencil clear, then
`glClearStencil(5)` alone) and narrow again with the DirectDraw stand-in's pitch alignment at 4 and 8
bytes (`SIS_PITCHALIGN`). Round 5 scenes (`tests/host/sis315_vendor/zs_orders.inc`, shared with the Mesa test):
zso_ds, zso_sd, zso_mask, zso_nodraw, zso_clr, zso_clr0, zso_clrmask and zso_trig (GL call orders for the 0x8B0C
shadow), zsel (the first-stencil-use calls in `GL_SELECT`) and zstop (planted depth words around a stencil
clear to 0 and the switch). Round 6 scenes: zpop (`glPopAttrib` after a `GL_SELECT` stencil enable), zpx,
zpx_draw, zpx_copy and zpx_bitmap (the pixel operations' stored values and shadow effects; also in
`zs_orders.inc`, with the stored-value table `zs_pix_expect`), and, vendor only, zgpa (the separate-stencil
entry points) and zpxdepth (the CPU path's depth writes). Round 7 scenes: zpx_none, zpx_read, zpx_readz,
zpx_readc, zpx_rpos, zpx_wpos and zpx_rpos_sel (in `zs_orders.inc`, with zs_pixel_shadow setting the raster position
before the depth mask changes), and, vendor only, zbm (the hardware bitmap: sizes, origins, raster depth and w,
colours, unpack state, depth, fog, blend, scissor, colour mask, culling, front buffer, textures before and in the
same batch, a mipmapped and a two-unit state, an invalid raster position, the 1021-value colour sweep bm_qc and the
same values as vertex colours, vc_points;
the bitmap cache's first 64 KiB is written after each mark) and zclip (the 3D clear's clip words). Round 8 scenes: zpx_rpos_fb and its control zpx_fb_none (in
`zs_orders.inc`), and, vendor only, zvc (the vertex colour packer, Section 7.4). Round 9 scenes
(`tests/host/sis315_vendor/lit_scenes.inc`, shared with the Mesa test, digests in its table `lit_expect`): zlit
(one lit triangle per lighting state change: lights, attenuation, spots, eight lights, materials, shininess, the
light-model words, two-sided, separate specular, every colour-material mode, model-views, normalisation and
rescaling, flat shading, lines, points, fog, a texture, lighting off), zlit2 (20 cutoffs, positions and spot
directions under four model-views, 64 colour-conversion marks, two-sided with clockwise front faces, rescaling,
the textured and colour-material layouts, the unlit words after lighting), zlitv (per-point materials) and
zlitcm (36 probes of the calls that make the ICD validate its lighting words); vendor only, zbig and zbig2 (long
primitives in every layout: the largest packet). Round 10 scenes (`tests/host/sis315_vendor/lit_calls.inc`, shared,
digests in the same table): zlitva (colour material with vertex arrays, display lists, immediate batches and
validations; per-vertex materials compiled into a list and the same points in immediate mode) and zlitcm2 (198
probes of the GL calls zlitcm did not probe, each changed and restored before the draw, and 50 same-value probes
of the trigger entry points); vendor only, zlitcap (`glEnable` of an enabled and `glDisable` of a disabled
capability, in states CiukiOS draws on Mesa's path). Round 11 scenes (`tests/host/sis315_vendor/pkt_calls.inc`, shared,
digests in the same table): zpkt and zpku (lit and unlit: every probe of zlitcm and zlitcm2, the same-value and
single-call forms of the closing calls and 31 drawing structures, each between two triangles), zpkc (the
colour-material colour after each kind of close), zpka (`glAccum` and the accumulation clear, the Mesa test's
context with an accumulation buffer) and zpkv (the `GL_ARB_vertex_program` entry points); vendor only, zpkb (a
`glBitmap` inside an open packet; its quad is in window coordinates of the harness's 256x256 window) and zpkx (the
entry points Mesa 6.5.3 lacks). The harness log lists each pixel format's accumulation bits: formats 2, 6 and 10
have 64. Round 12 scenes (shared, digests in the same table): zcap (`cap_calls.inc`: long primitives in every layout,
every primitive and path, separate draws, a draw after a clear, one-point draws; the capture bound is raised to 32
MiB for it, `SIS_CAPMAX`), zsgis (`ext_calls.inc`: `GL_SGIS_multitexture`; the includer resolves the entry points,
`LIT_PROC`) and zpkm (`px_calls.inc`: the copy-texture calls, the pixel calls in error cases and at an invalid
raster position, the colour matrix mode; the GL errors are the harness's `glGetError` reads, `PX_ERROR`); vendor
only, zext (the extension and version strings into the log). The DirectDraw stand-in returns from `Lock` the pixel
format the ICD requested at creation (`DDPF_ZBUFFER`, 32 bits for the depth surface), as DirectDraw does.
Scenes: clear, tri (Gouraud triangle), depth
(16/24/32-bit, eight functions, mask), blends (eight factor pairs, eight alpha functions, colour mask,
flat, cull), fog, tex/texmodes (A8R8G8B8 and R5G6B5, nearest/linear, repeat/clamp, four environments),
lines, points, scissor, viewport/depth range, perspective, window sizes 256x256 and 320x200, pitch 1024
and 2048, display depth 32 and 16 bits.

### 9.1 The vendor's extensions Mesa 6.5.3 lacks (round 12)

`sisgl.dll`'s `GL_EXTENSIONS` (both classes; `GL_VERSION` 1.2.1 on class 0x400, 1.3.0 on class 0x800) [C:zext] lists
three extensions Mesa 6.5.3 has no entry point for; CiukiOS implements them in software (none programs the chip in
the ICD either: no stream record, no packet close, no lighting validation [C:zpkx]), `sis315_render_proc` resolves
them for the module's `cm_get_proc`, the stage's `Driver.GetString` adds them to Mesa's string (Mesa 6.5.3 requires
that hook; the module had none, so `glGetString` reached a NULL hook), and the WGL front-end returns them from
`wglGetProcAddress` when the module resolves them and its string lists them (`sdk/mesa/generate_wgl_extensions.py`
`FAMILY`):
- `GL_SGIS_multitexture`, the earlier revision the ICD implements [C:zsgis, shared with the Mesa test; the round-12
  probes zsgis2 and zsgis3]: `TEXTURE0_SGIS` = 0x835E, `TEXTURE1_SGIS` = 0x835F (the OpenGL registry's revision
  1.20 has 0x83C7 and no `MultiTexCoordPointerSGIS`; the ICD refuses 0x83C7 with `GL_INVALID_ENUM`).
  `glSelectTextureSGIS` selects the server-side unit as `glActiveTextureARB` (binding, enables); a third unit
  (0x8360) is `GL_INVALID_OPERATION`, other values `GL_INVALID_ENUM`, inside glBegin/glEnd
  `GL_INVALID_OPERATION`. `glMultiTexCoord<n><T>[v]SGIS` and the alias `glMTexCoord2fSGIS` set unit 0x835E + i's
  coordinate; any other target, the ARB tokens included, is `GL_INVALID_ENUM`. `glSelectTextureCoordSetSGIS` is
  validated like `glSelectTextureSGIS` and otherwise has no effect (`glTexCoord` and the client arrays stay on
  unit 0), `glMultiTexCoordPointerSGIS` is accepted (a size outside 1-4 is `GL_INVALID_VALUE`) and no unit draws
  from its array.
- `GL_KTX_buffer_region` (Kinetix): `glBufferRegionEnabled` returns 1; `glNewBufferRegion` takes the front (0),
  back (1), depth (2) or stencil (3) buffer and returns handles counted from 1 for the process, 0 for another
  type without an error; `glReadBufferRegion` saves a rectangle, `glDrawBufferRegion` writes part of it back at
  another place, `glDeleteBufferRegion` frees it; an unknown handle does nothing [C:zsgis3; D:0x69080D34,
  0x69080DF0, 0x69080E4E, 0x69080F94]. CiukiOS copies through Mesa's renderbuffers (no fragment operations) after
  the pending chip stream; the ICD reads with its open packet unsent (report item R12-5).
- `GL_WIN_swap_hint`: `glAddSwapHintRectWIN` accepted, no error even for a negative size [C:zsgis3]; the CiukiOS
  swap copies the whole back buffer, which Microsoft's reference allows ("some hardware configurations can ignore
  the hint").

`GL_EXT_swap_control` (listed by the ICD in `GL_EXTENSIONS` as well as its WGL string) is not added: the SiS 315
swap is the kernel's present copy without an interval (`cm_swap_control` 0, report item R12-6). The ICD's other
exports outside its string (`GL_ATI_vertex_array_object`, `GL_ATI_element_array`, `GL_NV_vertex_array_range`) are
outside the scope (lead decision R11-1: the vendor's extension list), as are its `WGL_ARB_pbuffer`,
`WGL_ARB_pixel_format` and `WGL_ARB_render_texture`, which belong to the WGL front-end.

## 10. Exact-chip items

| Id | Item |
| --- | --- |
| E1 | SiS 315/315H (PCI 0310/0315, ICD class 0x200): no 3D builders in either ICD build; grammar unknown. The session plan refuses the class (`sis315_3d_class`) |
| E2 | the engine's VM base (Section 8) |
| E3 | the effect of the per-batch flush and end sequences (Section 6) and of the fixed context words |
| E4 | whether class 0x800 needs 0x8AC0 (AGP vertex buffer base) when vertices are sent in the queue |
| E5 | that the clip rectangle 0x8B64/0x8B68 bounds every pixel write of the 3D engine, including the hardware clipper's guard band and the pre-transformed clear and bitmap quads (the verifier relies on it); round 7: that the clear quad, whose clip the ICD names one column and one row past the rectangle (Section 7.2), writes no pixel in that column and row (the top-left rule); the verifier admits that clip only when the bytes it could reach past the depth surface are the session's texture heap |
| E6 | that the in-queue vertex packet is accepted in "packet mode" without the AGP vertex buffer on both classes |
| E7 | the per-pixel rules of the round 3 features, which the host model assumes: fog evaluated per vertex from |z_eye| and interpolated; GL's level-of-detail selection and trilinear blend; mirror and border sampling with a transparent black border; the stencil and depth operation order of GL |
| E8 | 3D idle and reset: `Q_STATUS` bits 28/25 (3D idle, 3D queue empty) as the DDX documents [X:sis310_accel.h:192-204]; reset effect on the 2D engine |
| E9 | the texture pitch: only the base-two logarithm is carried (Section 6.4); CiukiOS uses the vendor display driver's pitch (row bytes rounded up to 16, so at least 16 bytes); that the chip samples pitches of 16 and 32 bytes as the vendor driver programs them is the board check (the harness used 64-byte pitches for every pixel comparison) |
| E10 | the 24/8 depth field in the stencil layout: the ICD converts the depth buffer to the 32-bit encoding shifted right by two in bits [23:0] at the first stencil use and keeps the layout (Section 6.2), CiukiOS does the same; that the chip compares and writes that field and leaves bits [31:24] to the stencil (the ICD's own read-back decodes [25:0]) is the board check. Round 5 adds the 0x8B0C questions: whether depth is written when 0x8B0C [23:0] is zero and 0x8B04 bit 11 is clear (the ICD's order-dependent shadow sends that after stencil-then-depth enables), and whether the stencil write mask comes from 0x8B0C [31:24] or 0x8B54 [31:24] when they differ (0xFF and 0x33 in `zso_mask/c_don`); the board run draws the zso scenes and reads depth and stencil back |
| E14 | stencil test with the 32-bit layout (0x8B00 bit 22 with 0x8B08 `0xF08`/`0xF18`), which the ICD sends when the first stencil use happened in `GL_SELECT` [C:zsel/q_sdraw, zpop/r_pop]. Round 6 (lead decision 1): CiukiOS sends the same words and the verifier admits them on the 32-bit depth surface; the host model's reading is that the stencil then lives in bits [31:24] (where the ICD's own CPU pixel path stores it in that layout) over the 26-bit depth field, depth written first. The first board check draws zsel and zpop and reads the depth words back: which bits the chip tests and writes, and whether depth bits 24-25 survive |
| E16 | the chip's lighting (Section 5.1): the host model evaluates GL's per-vertex lighting equation from the registers as the ICD programs them (eye space from 0x95E0 and 0x9610, materials scaled by 255, light colours in [0, 1], the slots' attenuation and spot words, the source bits of 0x9A00, two-sided selection by orientation) and adds the separate specular colour before texturing; which of these the chip does exactly (per-vertex or per-pixel specular, the clamp points, what 0x8B04 bit 18 and 0x9400 bit 1 select, the use of the +0x54/+0x5C words) is the board check: the first run draws zlit and compares pixels |
| E17 | the provoking vertex of the chip's flat shading (0x8AE8 bits 30:28 = 3) for unlit and lit primitives: the ICD sends every vertex its own colour and normal, CiukiOS the GL provoking (last) vertex's for every vertex (lead decision 2 of round 9), which gives GL's result whichever vertex the chip takes |
| E11 | that the transform engine clips primitives crossing the near and far planes (the ICD sends them unclipped, Section 5) and how it treats vertices with w <= 0 |
| E12 | the first-use functional test's expectation (Section 11): the colour of two pixels after a 2D fill and one flat triangle; a correct engine that rasterises the triangle's diagonal edge differently from the model still passes, the test reads pixels away from the edges |
| E13 | the meaning of 0x8BB4/0x8C14 (unit +0x14): written `0xFFFFFFFF` in the first draw after a texture changed (a texture-cache invalidate is the plain reading), and the texture border colour register, which no capture shows (CiukiOS uses `GL_CLAMP_TO_BORDER` only with a transparent black border) |
| E18 | round 12: vertex packets longer than any capture shows (33792 words) up to the capacity rule's bound (Section 4: the 32768-word block plus a chunk of 144 eleven-word triangles, `SIS315_3D_MAX_PACKET` 37520): the ICD's rule sends them for fans and polygons from vertex arrays in the eleven-word layout; that the chip accepts them as the shorter ones is the board check (one such packet, pixels read back) |
| E19 | fx-sis315win (Section 12): the 2D engine's copy of one surface to another with distinct base addresses (0x8200/0x8210), pitches (0x8204, 0x8214 low half) and `DEV_HEIGHT` 0xFFF in 0x8214's high half, ROP 0xCC at the colour depth of 0x823C bits 17:16, queued in VRAM-queue records between the 3D engine's records, as xf86-video-sis 0.12.0's EXA copy (`sis310_accel.c SiSPrepareCopy`, `SiSCopy`) sends it; the DDX's XAA path the board already runs addresses one surface. The first board run presents a window and reads the screen back; the first-use test (Section 11) checks the copy's pixels on every session |
| E15 | the hardware bitmap (Section 7.3): what 0x8B04 bit 28, the texture bits `0x1400` without bit 9, format `0x62` and 0x8BAC/0x8BB0 mean (the host model reads them as: unit 0 sampled nearest only to drop fragments whose texel alpha, the high byte, is zero; the colour is the vertex colour, no combiner); whether the quad's z is the window depth and is fogged; which pixels the quad covers at fractional raster positions (the model: pixel centres at integer coordinates, top-left rule). The first board check draws the zbm scene and reads the pixels back |

## 11. The first-use functional test (CiukiOS)

Every 3D session runs, before the client's first stream, a kernel-built stream through the same verifier
and executor: the class's initialisation block, a 2D fill of the back buffer's top-left 16x16 square
(blue), and one flat red triangle (-1,-1), (1,-1), (-1,1) with an identity transform and the GL viewport
(0, H - 16, 16, 16), depth off. After the idle proof the kernel reads two pixels through its own view: one
inside the triangle (x 3, y 12) must be red and one outside (x 12, y 3) blue. The stream's floating-point
words are constants of that state (no floating point in the kernel); the host test compares the stream with
the encoder's for the same state, word for word. A queue or idle failure quarantines the provider; wrong
pixels from an idle engine lose only the 3D path for the boot (the session is handed back to 2D and the
attempt marker is kept); `src/kernel/drivers/video/sis/sis315_3d_owner.c`, `sis315_3d_gl.c`.

fx-sis315win: the test then runs the present's 2D copy (Section 12) on the pixels it just drew: the square's top-right
8x8 quarter (all fill colour) onto its bottom-left quarter (all triangle), the destination named through a second base
eight rows down, as a present names the scanout; after the idle proof the pixels (3, 12) and (7, 15) must hold the fill
colour (they held the triangle's before the copy) and (8, 12), right of the copy, still the triangle's. Wrong pixels or a
copy the DDX refuses lose the 3D path only; a copy or idle failure after the queue quarantines the provider.

## 12. The window present and the swap (CiukiOS, fx-sis315win)

Not part of the ICD's grammar: the kernel composes these commands itself, never from a client's words, and they do not
pass the verifier (they are not in the CiukiOS 3D grammar of Section 3, which keeps refusing 2D single writes).

A window drawable's session has one picture, a private plane of the window's size (pitch `width * bpp/8` rounded up to
64 bytes), which both FRONT and BACK name; its depth plane and texture heap follow it in the free region, disjoint from
the scanout. Its binding (`sis315_3d_binding.windowed`) has one colour surface and the scanout's range, which no surface,
depth tail or heap may touch, so the address rules of Sections 6.2, 6.4 and 7 keep every write of a window's stream inside
its planes.

The present copies the picture into the window's visible boxes, and the lease's swap copies the back buffer onto the
scanout as the single rectangle at 0,0, with the 2D engine through the same VRAM queue, as xf86-video-sis 0.12.0's EXA
copy for the 315/330 series [X:sis310_accel.c:1754-1812] builds it from the macros of [X:sis310_accel.h:298-570] (`SiSPrepareCopy` once, `SiSCopy`
per rectangle; each line below is one 128-bit record, `SIS_SPKC_HEADER` 0x16800000 + register, NIL 0x168F0000):

| Record | Words |
| --- | --- |
| `SiSSetupSRCPitchDSTRect` | `0x16808204`, source pitch; `0x16808214`, `0x0FFF0000 \| destination pitch` (`DEV_HEIGHT` 0xFFF) |
| `SiSSetupSRCDSTBase` | `0x16808200`, source offset; `0x16808210`, destination offset (video-memory offsets, Section 8) |
| `SiSSetupSRCDSTXY` (per rectangle) | `0x16808208`, `sx << 16 \| sy`; `0x1680820C`, `dx << 16 \| dy` |
| `SiSSetRectDoCMD` (per rectangle) | `0x16808218`, `h << 16 \| w`; `0x1680823C`, `depth << 16 \| 0xCC00` (depth 1 for 16 bpp, 2 for 32 bpp; ROP 0xCC is `SiSGetCopyROP(GXcopy)`); then the hardware write pointer |

The queue is the one the running DDX set up (`sis_driver.c SiSEnableTurboQueue`, VRAM mode), which matches Linux
sisfb's VRAM-queue sequence (v6.12 `sis_main.c sisfb_engine_init`); see `docs/design/gpu-historical-ports.md`
"fx-sis315win" for the comparison. Source and destination never overlap (upstream's EXA copy does not handle overlap).
The engine is proved idle after the copy (`SiSIdle`, Q_STATUS bit 31) before the present returns.
