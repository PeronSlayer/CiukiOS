# Complete Mesa SiS port

Implements [fx-mesasis](../directives/fx-mesasis.md) using the boundaries in
[Adding a family](../design/mesa-drm-port.md#adding-a-family).

## Research and decisions

- [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/): the supplied
  archive has SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
  Vendor the entire SiS directory, including the 6326 sources, but admit only
  the existing 300-series owner. Compile the original GL state, texture and
  vertex implementations, with local-memory PIO transport.
- [Linux v6.1.100 sis_mm.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/sis/sis_mm.c?h=v6.1.100)
  implements FB/AGP allocation and reclamation; it has **no command verifier**.
  Preserve its allocation and key/list lifecycle through private platform
  types, bounded allocators and the existing exclusive heap. Never claim the
  new register verifier is a Linux algorithm. Exact Linux web fetches were
  unavailable; supplied originals and their SHA256SUMS are the byte authority.
- [SiS-authored register definitions](https://chromium.googlesource.com/chromium/deps/mesa/+/3a0db227ffe90888ad760c61a63226988c974e00/src/mesa/drivers/dri/sis/sis_reg.h)
  and the pinned Mesa source specify the address units, pitches, texture
  formats and implicit ARGB fire registers. Preserve ordered register/value
  writes, including 8-bit end-list writes, in a copied per-context buffer.
  Kernel preflight checks the entire buffer before the owner replays any pair.
  DMA/AGP registers and CPU-source blits are excluded. Full texture footprints,
  render/depth formats, pitches and clips must stay in private extents.
- [XFree86 SiS documentation](https://www.xfree86.org/current/SiS.pdf), sections
  1 and 2.4, groups 300/305/540/630/730 and explains framebuffer/texture memory
  separation. Keep CiukiOS's existing PCI/MMIO/VRAM owner and reservation.
  No second PCI registration or application MMIO mapping is introduced.
- [Linux DRM range allocator documentation](https://docs.kernel.org/gpu/drm-mm.html#drm-mm-range-allocator)
  specifies smallest-fitting-hole allocation from its bottom for
  `DRM_MM_INSERT_BEST`. The bounded platform implementation preserves that
  policy, 16-byte units, coalesced free space and allocation failure codes.
  Its ID table permits 1,024 live objects and monotonically increasing keys;
  freeing a slot does not reuse its key. Tests cover fragmentation and more
  than 1,024 successive allocation/free operations.

The buffer transport, copied shadows, private attachments and upload/span
notifications form one platform adaptation of Mesa's mapped-I/O boundary.
Detailed changed-hunk and register inventories and host evidence follow below.


## Every upstream Mesa modification

All 31 originals (15 C units) are present and their original hashes match
the supplied archive. These are all changed hunks; other SiS files are
byte-identical. Compiler registration renames only the three loader/config
symbols so both complete drivers coexist in the shared archive.

| New file and line (each changed hunk) | Platform reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:37`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:57`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:82`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:98`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:124`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:149`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_alloc.c:185` | Private back/depth shadows with kernel-aligned VRAM offsets independent of RAM-pointer alignment; sentinel handles and zero-initialized UAPI records; PE CRT getpid spelling for disabled diagnostics. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_clear.c:56`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_clear.c:82` | Unsigned alpha/stencil shifts preserve bit patterns under UBSan. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_context.h:387`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_context.h:413`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_context.h:427` | Copied per-context MMIO, status, end markers and reservations; unsigned alpha packing. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_dd.c:212` | Private front-buffer base. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_lock.h:78` | Flush the copied sequence before releasing the DRI lock. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_screen.c:249` | Buffer the original frame-count register write. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_span.c:131`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_span.c:150`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_span.c:158` | Actual software-span shadow synchronization; unsigned stencil packing. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:226`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:380`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:433`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:471`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:531` | Exact GLuint callback type for UBSan; copied upload notifications after original texture storage. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_texstate.c:135`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_texstate.c:271`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_texstate.c:378` | Unsigned environment-alpha and negative LOD-bias shifts preserve bit patterns under UBSan. |

## Every Linux modification

| New file and line (each changed hunk) | Platform reason |
| --- | --- |
| `third_party/linux-dri1-drm/sis/sis_drm.h:27` | Private types replace drm.h; original internal UAPI records retained. |
| `third_party/linux-dri1-drm/sis/sis_drv.c:25`, `third_party/linux-dri1-drm/sis/sis_drv.c:33`, `third_party/linux-dri1-drm/sis/sis_drv.c:74`, `third_party/linux-dri1-drm/sis/sis_drv.c:86`, `third_party/linux-dri1-drm/sis/sis_drv.c:110`, `third_party/linux-dri1-drm/sis/sis_drv.c:152` | Private declarations; exclude Linux PCI bus mastering/registration and file operations. Retain original load, unload, open and postclose bodies. |
| `third_party/linux-dri1-drm/sis/sis_drv.h:28` | Private declarations replace Linux include dependencies. |
| `third_party/linux-dri1-drm/sis/sis_mm.c:31`, `third_party/linux-dri1-drm/sis/sis_mm.c:241`, `third_party/linux-dri1-drm/sis/sis_mm.c:293` | Private declarations and existing bounded owner idle proof; original FB/AGP init, allocation/free, reclamation and ioctl table bodies retained. |

The bounded allocator, ID and list platform types are private. The serialized
display worker supplies lock exclusion. Only original video-memory alloc/free
commands are admitted; the module alone initializes its heap and AGP stays
disabled. Keys return through existing CONTROL result scalars (`sequence_lo`
key, `sequence_hi` private offset); shared CONTROL payloads are input-only.
No shared transport change or client pointer is required.

## Exact register whitelist

Each row cites its pinned definition and a Mesa write. Vertex and texture
ranges are expanded to individual registers. EndPrimitiveList retains its
8-bit width; other writes are 32 bits. The final `0x8b60` write is unnamed in
this release but appears in its original mEndPrimitive macro. AGP, queue-base,
explicit-fire, palette, bump and unrelated registers are refused.

| Register | Offset | Pinned definition / original emitter |
| --- | --- | --- |
| `REG_SRC_ADDR` | `0x8200` | sis_reg.h:41, sis_screen.c:240 |
| `REG_SRC_PITCH` | `0x8204` | sis_reg.h:42, sis_clear.c:338, sis_screen.c:241 |
| `REG_SRC_X_Y` | `0x8208` | sis_reg.h:47, sis_screen.c:243 |
| `REG_DST_X_Y` | `0x820c` | sis_reg.h:48, sis_clear.c:340, sis_screen.c:244 |
| `REG_DST_ADDR` | `0x8210` | sis_reg.h:49, sis_clear.c:341, sis_screen.c:245 |
| `REG_DST_PITCH_HEIGHT` | `0x8214` | sis_reg.h:50, sis_clear.c:342, sis_screen.c:246 |
| `REG_WIDTH_HEIGHT` | `0x8218` | sis_reg.h:51, sis_clear.c:343, sis_screen.c:247 |
| `REG_PATFG` | `0x821c` | sis_reg.h:52, sis_clear.c:344 |
| `REG_BLIT_CMD` | `0x823c` | sis_reg.h:60, sis_clear.c:345, sis_screen.c:248 |
| `REG_CommandQueue` | `0x8240` | sis_reg.h:71, sis_clear.c:346, sis_screen.c:249 |
| `REG_3D_TSFSa` | `0x8800` | sis_reg.h:73, sis_tris.c:137 |
| `REG_3D_TSZa` | `0x8804` | sis_reg.h:74, sis_tris.c:132, sis_clear.c:287 |
| `REG_3D_TSXa` | `0x8808` | sis_reg.h:75, sis_tris.c:130, sis_clear.c:288 |
| `REG_3D_TSYa` | `0x880c` | sis_reg.h:76, sis_tris.c:131, sis_clear.c:289 |
| `REG_3D_TSARGBa` | `0x8810` | sis_reg.h:77, sis_tris.c:147, sis_clear.c:290 |
| `REG_3D_TSWGa` | `0x8814` | sis_reg.h:78, sis_tris.c:134 |
| `REG_3D_TSUAa` | `0x8818` | sis_reg.h:79, sis_tris.c:139 |
| `REG_3D_TSVAa` | `0x881c` | sis_reg.h:80, sis_tris.c:140 |
| `REG_3D_TSUBa` | `0x8820` | sis_reg.h:81, sis_tris.c:143 |
| `REG_3D_TSVBa` | `0x8824` | sis_reg.h:82, sis_tris.c:144 |
| `REG_3D_TSFSb` | `0x8830` | sis_reg.h:86, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSZb` | `0x8834` | sis_reg.h:87, sis_clear.c:292 |
| `REG_3D_TSXb` | `0x8838` | sis_reg.h:88, sis_clear.c:293 |
| `REG_3D_TSYb` | `0x883c` | sis_reg.h:89, sis_clear.c:294 |
| `REG_3D_TSARGBb` | `0x8840` | sis_reg.h:90, sis_clear.c:295 |
| `REG_3D_TSWGb` | `0x8844` | sis_reg.h:91, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSUAb` | `0x8848` | sis_reg.h:92, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSVAb` | `0x884c` | sis_reg.h:93, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSUBb` | `0x8850` | sis_reg.h:94, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSVBb` | `0x8854` | sis_reg.h:95, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSFSc` | `0x8860` | sis_reg.h:99, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSZc` | `0x8864` | sis_reg.h:100, sis_clear.c:297 |
| `REG_3D_TSXc` | `0x8868` | sis_reg.h:101, sis_clear.c:298 |
| `REG_3D_TSYc` | `0x886c` | sis_reg.h:102, sis_clear.c:299 |
| `REG_3D_TSARGBc` | `0x8870` | sis_reg.h:103, sis_clear.c:300 |
| `REG_3D_TSWGc` | `0x8874` | sis_reg.h:104, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSUAc` | `0x8878` | sis_reg.h:105, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSVAc` | `0x887c` | sis_reg.h:106, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSUBc` | `0x8880` | sis_reg.h:107, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_TSVBc` | `0x8884` | sis_reg.h:108, sis_tris.c:112 (base plus 0x30 per vertex) |
| `REG_3D_PrimitiveSet` | `0x89f8` | sis_reg.h:121, sis_tris.c:993, sis_clear.c:285 |
| `REG_3D_TEnable` | `0x8a00` | sis_reg.h:125, sis_context.c:413, sis_clear.c:229 |
| `REG_3D_TEnable2` | `0x8a04` | sis_reg.h:126, sis_context.c:422, sis_clear.c:230 |
| `REG_3D_ZSet` | `0x8a08` | sis_reg.h:128, sis_context.c:427, sis_clear.c:232 |
| `REG_3D_ZStWriteMask` | `0x8a10` | sis_reg.h:130, sis_context.c:428 |
| `REG_3D_ZAddress` | `0x8a14` | sis_reg.h:132, sis_context.c:429 |
| `REG_3D_AlphaSet` | `0x8a18` | sis_reg.h:133, sis_context.c:434 |
| `REG_3D_DstSet` | `0x8a20` | sis_reg.h:135, sis_context.c:437, sis_clear.c:236 |
| `REG_3D_DstAlphaWriteMask` | `0x8a24` | sis_reg.h:136, sis_context.c:438, sis_clear.c:238 |
| `REG_3D_DstAddress` | `0x8a28` | sis_reg.h:138, sis_context.c:439 |
| `REG_3D_LinePattern` | `0x8a2c` | sis_reg.h:140, sis_context.c:445 |
| `REG_3D_FogSet` | `0x8a30` | sis_reg.h:142, sis_context.c:451 |
| `REG_3D_FogFarDistance` | `0x8a34` | sis_reg.h:144, sis_context.c:453 |
| `REG_3D_FogInverseDistance` | `0x8a38` | sis_reg.h:145, sis_context.c:452 |
| `REG_3D_FogFactorDensity` | `0x8a3c` | sis_reg.h:146, sis_context.c:454 |
| `REG_3D_StencilSet` | `0x8a44` | sis_reg.h:148, sis_context.c:459, sis_clear.c:241 |
| `REG_3D_StencilSet2` | `0x8a48` | sis_reg.h:149, sis_context.c:460, sis_clear.c:242 |
| `REG_3D_DstBlendMode` | `0x8a50` | sis_reg.h:152, sis_context.c:465 |
| `REG_3D_ClipTopBottom` | `0x8a54` | sis_reg.h:154, sis_context.c:467, sis_tris.c:732, sis_clear.c:279 |
| `REG_3D_ClipLeftRight` | `0x8a58` | sis_reg.h:155, sis_context.c:468, sis_tris.c:733, sis_clear.c:280 |
| `REG_3D_TextureSet` | `0x8a7c` | sis_reg.h:168, sis_context.c:488 |
| `REG_3D_TextureMip` | `0x8a80` | sis_reg.h:170, sis_context.c:491 |
| `REG_3D_TextureTransparencyColorHigh` | `0x8a84` | sis_reg.h:172, sis_context.c:494 |
| `REG_3D_TextureTransparencyColorLow` | `0x8a88` | sis_reg.h:173, sis_context.c:495 |
| `REG_3D_TextureBorderColor` | `0x8a8c` | sis_reg.h:174, sis_context.c:499 |
| `REG_3D_TextureAddress0` | `0x8a90` | sis_reg.h:175, sis_context.c:532 |
| `REG_3D_TextureAddress1` | `0x8a94` | sis_reg.h:176, sis_context.c:505 |
| `REG_3D_TextureAddress2` | `0x8a98` | sis_reg.h:177, sis_context.c:527 |
| `REG_3D_TextureAddress3` | `0x8a9c` | sis_reg.h:178, sis_context.c:525 |
| `REG_3D_TextureAddress4` | `0x8aa0` | sis_reg.h:179, sis_context.c:522 |
| `REG_3D_TextureAddress5` | `0x8aa4` | sis_reg.h:180, sis_context.c:520 |
| `REG_3D_TextureAddress6` | `0x8aa8` | sis_reg.h:181, sis_context.c:517 |
| `REG_3D_TextureAddress7` | `0x8aac` | sis_reg.h:182, sis_context.c:515 |
| `REG_3D_TextureAddress8` | `0x8ab0` | sis_reg.h:183, sis_context.c:512 |
| `REG_3D_TextureAddress9` | `0x8ab4` | sis_reg.h:184, sis_context.c:510 |
| `REG_3D_TextureAddress10` | `0x8ab8` | sis_reg.h:185, sis_context.c:507 |
| `REG_3D_TextureAddress11` | `0x8abc` | sis_reg.h:186, sis_context.c:505 |
| `REG_3D_TexturePitch0` | `0x8ac0` | sis_reg.h:187, sis_context.c:533 |
| `REG_3D_TexturePitch2` | `0x8ac4` | sis_reg.h:189, sis_context.c:528 |
| `REG_3D_TexturePitch4` | `0x8ac8` | sis_reg.h:191, sis_context.c:523 |
| `REG_3D_TexturePitch6` | `0x8acc` | sis_reg.h:193, sis_context.c:518 |
| `REG_3D_TexturePitch8` | `0x8ad0` | sis_reg.h:195, sis_context.c:513 |
| `REG_3D_TexturePitch10` | `0x8ad4` | sis_reg.h:197, sis_context.c:508 |
| `REG_3D_Texture1Set` | `0x8adc` | sis_reg.h:199, sis_context.c:537 |
| `REG_3D_Texture1Mip` | `0x8ae0` | sis_reg.h:201, sis_context.c:539 |
| `REG_3D_Texture1BorderColor` | `0x8aec` | sis_reg.h:205, sis_context.c:542 |
| `REG_3D_Texture1Address0` | `0x8af0` | sis_reg.h:206, sis_context.c:576 |
| `REG_3D_Texture1Address1` | `0x8af4` | sis_reg.h:207, sis_context.c:549 |
| `REG_3D_Texture1Address2` | `0x8af8` | sis_reg.h:208, sis_context.c:571 |
| `REG_3D_Texture1Address3` | `0x8afc` | sis_reg.h:209, sis_context.c:569 |
| `REG_3D_Texture1Address4` | `0x8b00` | sis_reg.h:210, sis_context.c:566 |
| `REG_3D_Texture1Address5` | `0x8b04` | sis_reg.h:211, sis_context.c:564 |
| `REG_3D_Texture1Address6` | `0x8b08` | sis_reg.h:212, sis_context.c:561 |
| `REG_3D_Texture1Address7` | `0x8b0c` | sis_reg.h:213, sis_context.c:559 |
| `REG_3D_Texture1Address8` | `0x8b10` | sis_reg.h:214, sis_context.c:556 |
| `REG_3D_Texture1Address9` | `0x8b14` | sis_reg.h:215, sis_context.c:554 |
| `REG_3D_Texture1Address10` | `0x8b18` | sis_reg.h:216, sis_context.c:551 |
| `REG_3D_Texture1Address11` | `0x8b1c` | sis_reg.h:217, sis_context.c:549 |
| `REG_3D_Texture1Pitch0` | `0x8b20` | sis_reg.h:218, sis_context.c:577 |
| `REG_3D_Texture1Pitch2` | `0x8b24` | sis_reg.h:220, sis_context.c:572 |
| `REG_3D_Texture1Pitch4` | `0x8b28` | sis_reg.h:222, sis_context.c:567 |
| `REG_3D_Texture1Pitch6` | `0x8b2c` | sis_reg.h:224, sis_context.c:562 |
| `REG_3D_Texture1Pitch8` | `0x8b30` | sis_reg.h:226, sis_context.c:557 |
| `REG_3D_Texture1Pitch10` | `0x8b34` | sis_reg.h:228, sis_context.c:552 |
| `REG_3D_TextureBlendFactor` | `0x8b3c` | sis_reg.h:230, sis_context.c:583 |
| `REG_3D_TextureColorBlendSet0` | `0x8b40` | sis_reg.h:231, sis_context.c:584 |
| `REG_3D_TextureColorBlendSet1` | `0x8b44` | sis_reg.h:232, sis_context.c:589 |
| `REG_3D_TextureAlphaBlendSet0` | `0x8b48` | sis_reg.h:233, sis_context.c:585 |
| `REG_3D_TextureAlphaBlendSet1` | `0x8b4c` | sis_reg.h:234, sis_context.c:590 |
| `REG_3D_Stipple0` | `0x8b60` | sis_reg.h:244, sis_context.h:419 (original end marker) |
| `REG_3D_EndPrimitiveList` | `0x8b50` (8-bit) | sis_reg.h:238, sis_context.h:418 |

## Owner and validation boundaries

Only the existing nominated, qualified, live 300-series owner opens this
module. Color bits must match its already qualified scanout. Private
front/back/depth and texture extents have page guards; OPEN zeros the heap.
Destination and Z addresses, formats, pitches, clips and full texture mip
footprints in live allocations are preflighted. No invalid stream emits a
prefix. The owner replays pairs in order, proves idle and restores all touched
shared registers and SR1E; batches reestablish retained context state without
replaying trigger operands. Only authenticated PRESENT addresses scanout.

Real Mesa GL and production WGL tests cover both Q3 blend pairs, LEQUAL,
512-square and 8-square textures, LINEAR, REPEAT/CLAMP, MODULATE and both units,
with zero software spans. The default upstream 16-bit texture choice uploads
524,416 bytes once; subsequent unchanged frames upload nothing. Independent
register observers and a real-owner fixture check the actual verifier,
restoration, rejection, guard lifecycle and failed-close retention. These are
protocol/state checks, not silicon raster or timing qualification.

The shared dispatcher and WGL bridge are unchanged. Their exclusive heap,
PID/token/generation/handle, fullscreen/window lease and fixed-provider rules
apply. No public ABI or installed SDK header changes. Shared additions only
register sources, private symbols/includes, host tests and image license files.
The installed native libGL provider is unchanged, as in the shared contract;
native static Mesa uses the same copied device adapter.

The report records exact host commands. The lead must supply canonical build,
acceptance and hardware evidence and complete default LeakSanitizer runs
outside the ptrace-restricted implementer sandbox. No QEMU, systemd scope,
image build, commit or diary edit was run here.

The existing shared copied-device adapter bounds its framebuffer shadow at
32 MiB (`sdk/mesa/device.c`). When the qualified owner reserves more VRAM,
this module plans a private subheap ending at that existing bound. A 64 MiB
owner therefore remains admissible without changing its reservation or any
shared memory limit. The real-owner fixture checks that QUERY geometry.
RAM-shadow pointers are only word-aligned; attachments retain their exact
kernel-aligned offsets instead of rounding a RAM pointer to GPU alignment.
The GL fixture deliberately offsets its RAM shadow by eight bytes.

## Lead integration notes (2026-11-14): teardown leak

- Upstream Mesa 7.11.2 leak, fixed in the glue without changing upstream files:
  `sisDeleteTexture` (`third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c:197`;
  [mesa-7.11.2 tag](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_tex.c))
  returns before `_mesa_delete_texture_object` whenever `DriverData` is NULL. The
  default textures of every share group, the proxy textures of every context and any
  object never given an image are therefore never freed: LeakSanitizer reported 8
  `_mesa_alloc_shared_state` and 8 `alloc_proxy_textures` objects per context (16
  objects in `mesa_sis_test`, 40 allocations in the WGL fixture). Every other
  classic driver in the archive (Savage, MGA, i810, r128) frees the core object
  unconditionally. `sdk/mesa/drivers/sis/sis.c` installs `sis_delete_texture` as
  `ctx->Driver.DeleteTexture` right after `CreateContext`: it calls the original
  callback unchanged and then performs only the core free it skipped. The SiS
  classic driver was removed in Mesa 8.0, so no later upstream fix exists.
- The default-policy LeakSanitizer runs of `test_mesa_sis.py` and
  `test_mesa_sis_wgl.py` are the regression: both fail on the previous glue.
